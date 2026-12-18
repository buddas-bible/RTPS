"""Verify S10 in an editor launched with RTPS_BURNT_VEGETATION_TEST_DIR."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u
import sys
sys.path.insert(0, str(Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / "Tools"))
try:
    from RTPSGrassFireProbe import build_probe, read_state
finally:
    sys.path.pop(0)



output = Path(os.environ["RTPS_BURNT_VEGETATION_TEST_DIR"]) / "S10-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "input": "G bound handler", "stage": "material_graph", "burn_samples": []}
deadline = time.monotonic() + 240
ready_at = None
started = None
samples = {}


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(report, indent=2), encoding="utf-8")
    pending.replace(output)


def finish(passed, error=None):
    report.update(result="PASS" if passed else "FAIL", error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def check_tint(material):
    lib = u.MaterialEditingLibrary

    def inputs(expr):
        return list(lib.get_inputs_for_material_expression(material, expr))

    result = {}
    for index, name in ((16, "base_color"), (13, "subsurface")):
        reroute = u.find_object(material, f"MaterialExpressionNamedRerouteDeclaration_{index}")
        [blend] = inputs(reroute)
        assert isinstance(blend, u.MaterialExpressionLinearInterpolate)
        original, char, interpolator = inputs(blend)
        assert original and isinstance(interpolator, u.MaterialExpressionVertexInterpolator)
        [flag] = inputs(interpolator)
        if isinstance(flag, u.MaterialExpressionCustom):
            flag, state = inputs(flag)
            assert isinstance(state, u.MaterialExpressionCustom)
            assert "StateTex.Load" in state.get_editor_property("code")
        assert isinstance(flag, u.MaterialExpressionPerInstanceCustomData)
        assert flag.get_editor_property("data_index") == 2
        color = char.get_editor_property("constant")
        result[name] = [color.r, color.g, color.b]
        assert 0.0 < max(result[name]) < 0.03
    return result


def cell_key(position):
    return math.floor(position.x / 100), math.floor(position.y / 100)


def observe(grid, location):
    s = grid.get_cell_at_location(location)
    return {"moisture": round(s.moisture, 4), "instances": s.instance_count, "fuel": s.fuel, "progress": s.burn_progress,
            "burning": s.burning, "burnt": s.burnt}


def has_local_flame(world, location):
    for effect in u.ObjectIterator(u.NiagaraComponent):
        if (effect.get_world() == world and effect.get_asset() == fire and effect.is_active()
                and cell_key(effect.get_world_location()) == cell_key(location)):
            intensity, valid = effect.get_variable_float("User.FireIntensity")
            if valid and intensity > 0:
                return True
    return False


def blade_sample(component, index):
    transform = component.get_instance_transform(index, True)
    stride = component.get_editor_property("num_custom_data_floats")
    data = component.get_editor_property("per_instance_sm_custom_data")
    values = [data[index * stride + channel] if channel < stride else 0.0 for channel in range(3)]
    scale = transform.scale3d
    return {"scale": math.sqrt(scale.x ** 2 + scale.y ** 2 + scale.z ** 2),
            "custom_shape": values[:2], "burnt_channel": values[2]}


def tick(_):
    global ready_at, started, seed, normal, direct, behind, grid, wind_targets
    try:
        assert time.monotonic() < deadline, "Timed out waiting for the burnt vegetation test"
        world = editor.get_game_world()
        pc = u.GameplayStatics.get_player_controller(world, 0) if world else None
        pawn = pc.get_controlled_pawn() if pc else None
        if not pawn:
            return True
        now = u.GameplayStatics.get_time_seconds(world)
        if ready_at is None:
            ready_at = now
        if now - ready_at < 5.0:
            return True
        if report["stage"] == "wait_for_pawn":
            report["stage"] = "ignition"
            grid = next(s for s in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if s.get_outer() == world)
            # Test the moisture fallback independently from the authored demo zones, only in PIE.
            for data in list(u.ObjectIterator(u.RTPSGrassLandscapeData)):
                if data.get_world() == world:
                    data.destroy_actor()
            pos = pawn.get_actor_location()
            x, y = cell_key(pos)
            seed = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, pos.z)
            normal = seed + u.Vector(-100, 0, 0)
            for dx, dy in ((1, 0), (0, 1), (0, -1), (-3, 0), (-2, 1), (-2, -1), (-1, 1), (-1, -1)):
                grid.set_cell_moisture(seed + u.Vector(dx * 100, dy * 100, 0), 0.9)
            direct = seed + u.Vector(100, 0, 0)
            grid.set_cell_moisture(seed, 0.1)
            grid.set_cell_moisture(normal, 1.0)
            grid.set_cell_moisture(direct, 1.0)
            wind_targets = {"downwind": seed + u.Vector(0, 100, 0),
                            "upwind": seed + u.Vector(0, -100, 0)}
            for cell in wind_targets.values():
                assert observe(grid, cell)["instances"] > 0
                grid.set_cell_moisture(cell, 0.1)
            u.MaterialLibrary.set_vector_parameter_value(world, wind, "WindDirection", u.LinearColor(0, 1, 0))
            u.MaterialLibrary.set_scalar_parameter_value(world, wind, "WindStrength", 1)
            report["wind"] = {"direction": [0, 1, 0], "strength": 1, "first_burning_seconds": {}}
            report["normal_saw_flame"] = False
            report["direct_saw_flame"] = False
            behind = normal + u.Vector(-100, 0, 0)
            grid.set_cell_moisture(behind, 0.15)
            for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
                if component.get_world() != world:
                    continue
                source = component.get_material(0)
                while isinstance(source, u.MaterialInstanceDynamic):
                    source = source.get_editor_property("parent")
                if source != grass:
                    continue
                for index in component.get_instances_overlapping_sphere(seed, 240.0, True):
                    key = cell_key(component.get_instance_transform(index, True).translation)
                    if key == (x, y):
                        samples.setdefault("seed", (component, index))
                    elif key == (x + 1, y):
                        samples.setdefault("direct", (component, index))
                    elif key == (x - 1, y):
                        samples.setdefault("normal", (component, index))
                    if len(samples) == 3:
                        break
                if len(samples) == 3:
                    break
            assert len(samples) == 3, "Missing dry, normal, or wet control instances"
            report["before"] = observe(grid, seed)
            report["blades_before"] = {k: blade_sample(*v) for k, v in samples.items()}
            report["direct_before"] = observe(grid, direct)
            report["normal_before"] = observe(grid, normal)
            report["behind_before"] = observe(grid, behind)
            assert report["behind_before"]["instances"] > 0
            for name, (component, index) in list(samples.items()):
                samples[name] = (component, component.get_instance_transform(index, True).translation)
            started = now
            report["stage"] = "direct_moisture_one"
            assert pawn.set_actor_location(direct, False, True)
            pawn.ignite_test_grass()
            write()
            return True

        if report["stage"] == "direct_moisture_one":
            direct_state = observe(grid, direct)
            assert direct_state["moisture"] == 1.0
            report["dry_neighbor_during_direct_ignition"] = observe(grid, seed)
            assert report["dry_neighbor_during_direct_ignition"] == report["before"], (
                "Directly ignited Moisture 1 grass spread fire to its dry neighbor"
            )
            report["direct_saw_flame"] |= direct_state["burning"] and has_local_flame(world, direct)
            if not direct_state["burnt"]:
                assert now - started < 7.0, "G did not scorch Moisture 1 grass"
                return True
            assert report["direct_saw_flame"] and not direct_state["burning"] and direct_state["progress"] == 1.0
            assert direct_state["instances"] == report["direct_before"]["instances"]
            report["direct_after"] = direct_state
            assert pawn.set_actor_location(seed, False, True)
            pawn.ignite_test_grass()
            started = now
            report["stage"] = "fuel_and_progress"
            return True

        if report["stage"] == "reignition":
            normal_state = observe(grid, normal)
            assert normal_state == report["normal_after_drying"], "Scorched grass changed after another G press"
            assert observe(grid, behind) == report["behind_before"], "Scorched grass spread fire after drying"
            if now - started < 5.0:
                return True
            report["reignite_after"] = normal_state
            report["behind_after_reignite"] = observe(grid, behind)
            report["stage"] = "complete"
            return finish(True)

        state = observe(grid, seed)
        assert state["moisture"] == 0.1, "G changed dry grass moisture"
        previous = report["burn_samples"][-1] if report["burn_samples"] else report["before"]
        assert state["progress"] >= previous["progress"] and state["fuel"] <= previous["fuel"]
        report["burn_samples"].append(state)
        normal_state = observe(grid, normal)
        report["normal_saw_flame"] |= normal_state["burning"] and has_local_flame(world, normal)
        for name, cell in wind_targets.items():
            if observe(grid, cell)["burning"]:
                report["wind"]["first_burning_seconds"].setdefault(name, round(now - started, 4))
        assert observe(grid, behind) == report["behind_before"], "Fire crossed the normal grass"
        if not state["burnt"] or not normal_state["burnt"] or now - started < 8.5:
            assert now - started < 10.0, "Expected consumed and scorched cells"
            return True
        report["after"] = state
        assert state["fuel"] == 0.0 and state["progress"] == 1.0 and not state["burning"]
        assert any(0.0 < s["progress"] < 1.0 for s in report["burn_samples"])
        report["stage"] = "burnt_appearance"
        report["blades_after"] = {}
        for name, (component, root) in samples.items():
            matches = [
                index for index in component.get_instances_overlapping_sphere(root, 10.0, True)
                if (component.get_instance_transform(index, True).translation - root).length() < 0.01
            ]
            if name == "seed":
                assert not matches and state["instances"] == 0, "Dry grass remained after burnout"
                continue
            assert len(matches) == 1, (name, matches)
            report["blades_after"][name] = blade_sample(component, matches[0])
        report["normal_after"] = normal_state
        report["behind_after"] = observe(grid, behind)
        assert normal_state["instances"] == report["normal_before"]["instances"]
        assert report["normal_saw_flame"] and not normal_state["burning"] and normal_state["progress"] == 1.0
        times = report["wind"]["first_burning_seconds"]
        assert times["downwind"] + 0.5 < times["upwind"], times
        report["wind"]["after"] = {name: observe(grid, cell) for name, cell in wind_targets.items()}
        assert all(s["burnt"] and s["instances"] == 0 for s in report["wind"]["after"].values())
        runtime = samples["normal"][0].get_material(0)
        if isinstance(runtime, u.MaterialInstanceDynamic):
            values = read_state(probe, world, runtime.get_texture_parameter_value("GrassFireState"),
                                {"normal": normal, "direct": direct, "seed": seed})
            report["fire_texels"] = values
            assert values["seed"] > 0.99
            for name in ("normal", "direct"):
                assert abs(values[name] - 128 / 255) < 0.01, values
                report["blades_after"][name]["burnt_channel"] = round(values[name] * 255) / 128
        normal_before = report["blades_before"]["normal"]
        normal_after = report["blades_after"]["normal"]
        report["normal_scale_ratio"] = normal_after["scale"] / normal_before["scale"]
        assert math.isclose(report["normal_scale_ratio"], 1.0, abs_tol=0.001)
        assert normal_after["burnt_channel"] == 1.0 and normal_after["custom_shape"] == normal_before["custom_shape"]
        direct_before = report["blades_before"]["direct"]
        direct_after = report["blades_after"]["direct"]
        assert direct_after["burnt_channel"] == 1.0
        assert direct_after["custom_shape"] == direct_before["custom_shape"]
        assert math.isclose(direct_after["scale"], direct_before["scale"], abs_tol=0.001)
        report["stage"] = "reignition"
        grid.set_cell_moisture(normal, 0.0)
        report["normal_after_drying"] = observe(grid, normal)
        assert report["normal_after_drying"] == {**normal_state, "moisture": 0.0}
        assert pawn.set_actor_location(normal, False, True)
        pawn.ignite_test_grass()
        started = now
        write()
        return True
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    grass = u.load_asset("/Game/Materials/M_Grass3")
    wind = u.load_asset("/Game/Materials/MPC_Wind")
    fire = u.load_asset("/Game/Materials/VegetationFire/NS_VegetationFire")
    report["burnt_material_tint"] = check_tint(grass)
    report["stage"] = "load_level"
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    report["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    probe = build_probe()
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.10)
except Exception:
    finish(False, traceback.format_exc())
