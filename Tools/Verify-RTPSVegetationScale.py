"""Benchmark BezierGrassTest in PIE. Set RTPS_VEGETATION_SCALE_DIR before launch."""

import json
import math
import os
import statistics
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_VEGETATION_SCALE_DIR"])
output = folder / "S13-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_level"}
deadline = time.monotonic() + 300
ready = started = None
fire_warmup = fire_warmup_ready_at = None
warmup_enabled = os.environ.get("RTPS_VEGETATION_PROFILE_WARMUP") == "1"
last_frame = None
frame_ms = []
samples = []
check_restore = os.environ.get("RTPS_VEGETATION_EXPECT_RESTORE") == "1"
profile_seconds = 2.0
restore_started = None
piece_count = None


def grass_sample(world, location):
    for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if component.get_world() != world:
            continue
        mesh = component.get_editor_property("static_mesh")
        if not mesh or mesh.get_name() != "SM_Grass":
            continue
        for index in component.get_instances_overlapping_sphere(location, 190, True):
            transform = component.get_instance_transform(index, True)
            root = transform.translation
            if (math.floor(root.x / 100), math.floor(root.y / 100)) == (
                    math.floor(location.x / 100), math.floor(location.y / 100)):
                return component, transform
    raise AssertionError("No PCG grass sample in the selected cell")


def indices_at(component, root):
    return [i for i in component.get_instances_overlapping_sphere(root, 150, True)
            if u.MathLibrary.vector_distance(component.get_instance_transform(i, True).translation, root) < 0.005]


def grass_components(actor):
    return [c for c in actor.get_components_by_class(u.InstancedStaticMeshComponent)
            if (mesh := c.get_editor_property("static_mesh")) and mesh.get_name() == "SM_Grass"]


def write():
    output.write_text(json.dumps(report, indent=2), encoding="utf-8")


def finish(ok, error=None):
    report.update(result="PASS" if ok else "FAIL", error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def timing(values):
    ordered = sorted(values)
    return {"samples": len(ordered), "median_ms": statistics.median(ordered),
            "p95_ms": ordered[math.ceil(0.95 * len(ordered)) - 1], "max_ms": ordered[-1]}


def tick(_):
    global ready, started, grid, cells, border, seed, last_frame, next_sample, piece_count
    global fire_warmup, fire_warmup_ready_at
    global cut_sample, burnt_sample, normal_sample, normal_before, restore_started, before_move, movement_phase
    global cut_owner, burnt_owner, normal_owner, pcg_components, expected_counts, regeneration_phase
    try:
        assert time.monotonic() < deadline, "Timed out waiting for vegetation benchmark"
        world = editor.get_game_world()
        pc = u.GameplayStatics.get_player_controller(world, 0) if world else None
        pawn = pc.get_controlled_pawn() if pc else None
        if not pawn:
            return True
        now = u.GameplayStatics.get_time_seconds(world)
        if ready is None:
            ready = now
        if warmup_enabled and fire_warmup_ready_at is None and fire_warmup is None:
            report["stage"] = "warmup"
            fire_warmup = u.NiagaraFunctionLibrary.spawn_system_at_location(
                world, fire, pawn.get_actor_location(), pre_cull_check=False)
            assert fire_warmup, "Could not spawn the fire warm-up effect"
            fire_warmup.set_variable_float("User.FireIntensity", 0.5)
            write()
        if warmup_enabled and fire_warmup_ready_at is None:
            if not fire_warmup.is_active():
                return True
            fire_warmup_ready_at = now
        if fire_warmup is not None:
            if now - fire_warmup_ready_at < 1.0:
                return True
            fire_warmup.set_variable_float("User.FireIntensity", 0.0)
            fire_warmup.deactivate()
            fire_warmup = None
            report["fire_warmup_seconds"] = now - ready
            ready = now
        if now - ready < 5:
            return True
        if started is None:
            report["stage"] = "large_cut"
            grid = next(item for item in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if item.get_outer() == world)
            original = pawn.get_actor_location()
            seed = u.Vector(math.floor(original.x / 100) * 100 + 50,
                            math.floor(original.y / 100) * 100 + 50, original.z)
            cells = [seed + u.Vector(x * 100, y * 100, 0) for x in range(-3, 4) for y in range(-3, 4)]
            border = [seed + u.Vector(x * 100, y * 100, 0)
                      for x in range(-4, 5) for y in range(-4, 5) if max(abs(x), abs(y)) == 4]
            for location in cells:
                grid.set_cell_moisture(location, 0.15)
            for location in border:
                grid.set_cell_moisture(location, 0.9)
            if check_restore:
                cut_sample = grass_sample(world, seed)
                burnt_sample = grass_sample(world, seed + u.Vector(300, 300, 0))
                normal_location = seed + u.Vector(400, 300, 0)
                normal_sample = grass_sample(world, normal_location)
                normal_before = grid.get_cell_at_location(normal_location).instance_count
            u.SystemLibrary.execute_console_command(world, "r.GPUCsvStatsEnabled 1", pc)
            u.SystemLibrary.execute_console_command(world, "csvprofile start", pc)
            u.MaterialLibrary.set_scalar_parameter_value(world, interaction, "CutRadius", 320.0)
            start = time.perf_counter()
            cuts = pawn.capture_grass_cut()
            report["cut_ms"] = (time.perf_counter() - start) * 1000
            report["cut_instances"] = cuts
            assert cuts >= 1000, cuts
            start = time.perf_counter()
            report["repeat_cut_instances"] = pawn.capture_grass_cut()
            report["repeat_cut_ms"] = (time.perf_counter() - start) * 1000
            assert report["repeat_cut_instances"] == 0
            # Match the starting load. Wet border cells reject spread on S12,
            # while the current build cannot reach them before this window ends.
            ignition_inputs = []
            for location in cells:
                cell = grid.get_cell_at_location(location)
                if cell.instance_count > 0 and cell.fuel > 0.0001:
                    assert grid.try_ignite_cell(location)
                    ignition_inputs.append({"cell": [cell.coordinates.x, cell.coordinates.y],
                                            "instances": cell.instance_count, "fuel": round(cell.fuel, 4)})
            assert len(ignition_inputs) >= 24
            report["ignition_inputs"] = ignition_inputs
            report["profile_seconds"] = profile_seconds
            report["stage"] = "fire_spread"
            started = now
            next_sample = now
            write()
            return True
        if restore_started is not None:
            assert now - restore_started < 90, "PCG graph did not restore its cut and burnt state"
            if regeneration_phase == "cleanup":
                if any(pcg.get_editor_property("generated") for pcg in pcg_components):
                    return True
                assert not any(grass_components(owner) for owner in expected_counts)
                for pcg in pcg_components:
                    pcg.generate_local(True)
                regeneration_phase = "regeneration"
                return True
            if not all(pcg.get_editor_property("generated") for pcg in pcg_components):
                return True
            if any(sum(c.get_instance_count() for c in grass_components(owner)) != expected
                   for owner, expected in expected_counts.items()):
                return True
            cut_transform = cut_sample[1]
            burnt_transform = burnt_sample[1]
            assert not any(indices_at(component, cut_transform.translation) for component in grass_components(cut_owner))
            assert not any(indices_at(component, burnt_transform.translation)
                           for component in grass_components(burnt_owner))
            burnt_cell = grid.get_cell_at_location(burnt_transform.translation)
            assert burnt_cell.burnt and burnt_cell.instance_count == 0
            normal_root = normal_sample[1].translation
            normal_cell = grid.get_cell_at_location(normal_root)
            if not normal_cell.burnt or normal_cell.instance_count != normal_before:
                return True
            normal_matches = [(component, index) for component in grass_components(normal_owner)
                              for index in indices_at(component, normal_root)]
            if len(normal_matches) != 1:
                return True
            normal_component, normal_index = normal_matches[0]
            stride = normal_component.get_editor_property("num_custom_data_floats")
            data = normal_component.get_editor_property("per_instance_sm_custom_data")
            scorch = data[normal_index * stride + 2] if stride > 2 else 0
            if scorch != 1:
                return True
            assert (normal_component.get_instance_transform(normal_index, True).scale3d
                    - normal_sample[1].scale3d).length() < 0.001
            assert math.isclose(grid.get_cell_at_location(seed).moisture, 0.15, abs_tol=0.0001)
            report["restore"] = {"cut_root_removed_again": True, "burnt_root_removed_again": True,
                                 "burnt_cell_instances": burnt_cell.instance_count, "moisture_retained": True,
                                 "normal_grass_scorch": scorch, "normal_instances_before": normal_before,
                                 "normal_instances_regenerated": normal_cell.instance_count,
                                 "pcg_components": [pcg.get_path_name() for pcg in pcg_components],
                                 "restored_instance_counts": list(expected_counts.values())}
            report["stage"] = "complete"
            return finish(True)
        if check_restore and "movement" in report:
            if movement_phase == "away":
                assert grid.get_cell_at_location(burnt_sample[1].translation).burnt
                assert pawn.set_actor_location(before_move, False, True)
                movement_phase = "return"
                return True
            assert grid.get_cell_at_location(burnt_sample[1].translation).burnt
            cut_component, cut_transform = cut_sample
            burnt_component, burnt_transform = burnt_sample
            normal_component, normal_transform = normal_sample
            normal_cell = grid.get_cell_at_location(normal_transform.translation)
            if normal_cell.burning:
                return True
            assert normal_cell.burnt and normal_cell.instance_count == normal_before
            assert not indices_at(cut_component, cut_transform.translation)
            assert not indices_at(burnt_component, burnt_transform.translation)
            cut_owner, burnt_owner = cut_component.get_owner(), burnt_component.get_owner()
            normal_owner = normal_component.get_owner()
            expected_counts = {owner: sum(c.get_instance_count() for c in grass_components(owner))
                               for owner in (cut_owner, burnt_owner, normal_owner)}
            pcg_components = [owner.get_component_by_class(u.PCGComponent) for owner in expected_counts]
            assert pcg_components and all(pcg and pcg.get_editor_property("generated") for pcg in pcg_components)
            for pcg in pcg_components:
                pcg.cleanup_local(True)
            regeneration_phase = "cleanup"
            restore_started = now
            report["stage"] = "pcg_regeneration"
            write()
            return True
        if report["stage"] == "settle_fire":
            if any(grid.get_cell_at_location(location).burning for location in cells + border):
                return True
            report["stage"] = "player_movement"
            before_move = pawn.get_actor_location()
            assert pawn.set_actor_location(before_move + u.Vector(4000, 0, 0), False, True)
            report["movement"] = {"distance_cm": 4000, "burnt_cell_before_move": True}
            movement_phase = "away"
            write()
            return True
        wall = time.perf_counter()
        if last_frame is not None:
            frame_ms.append((wall - last_frame) * 1000)
        last_frame = wall
        if piece_count is None:
            for obj in u.ObjectIterator(u.NiagaraComponent):
                if obj.get_world() == world and obj.get_asset() == cut_pieces and obj.is_active():
                    piece_count = len(u.NiagaraDataInterfaceArrayFunctionLibrary.get_niagara_array_vector4(
                        obj, "User.Endpoints"))
                    break
        if now >= next_sample:
            next_sample += 0.25
            start = time.perf_counter()
            states = [grid.get_cell_at_location(p) for p in cells]
            query_ms = (time.perf_counter() - start) * 1000
            border_burning = sum(grid.get_cell_at_location(p).burning for p in border)
            live = sum(obj.get_world() == world and obj.get_asset() == fire and obj.is_active()
                       for obj in u.ObjectIterator(u.NiagaraComponent))
            samples.append({"seconds": now - started, "burning": sum(s.burning for s in states),
                            "border_burning": border_burning, "burnt": sum(s.burnt for s in states),
                            "fire_components": live, "query_ms": query_ms})
        if now - started < profile_seconds:
            return True
        u.SystemLibrary.execute_console_command(world, "csvprofile stop", pc)
        report["frame_wall"] = timing(frame_ms)
        report["grid_query"] = timing([s["query_ms"] for s in samples])
        report["fire_samples"] = samples
        report["max_burning"] = max(s["burning"] for s in samples)
        report["max_fire_components"] = max(s["fire_components"] for s in samples)
        report["cut_niagara_pieces"] = piece_count
        assert all(s["burning"] == len(report["ignition_inputs"]) and not s["border_burning"]
                   for s in samples), "Active fire workload changed during the profile"
        assert piece_count
        if check_restore:
            assert report["max_fire_components"] <= 24 and piece_count <= 1024
            report["stage"] = "settle_fire"
            write()
            return True
        report["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    interaction = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    fire = u.load_asset("/Game/Materials/VegetationFire/NS_VegetationFire")
    cut_pieces = u.load_asset("/Game/Materials/NS_GrassCutPieces")
    assert interaction and fire and cut_pieces and levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.0)
except Exception:
    finish(False, traceback.format_exc())
