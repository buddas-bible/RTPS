"""Verify the first distant fire without spawning a Niagara warm-up effect."""
import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


output = Path(os.environ["RTPS_DISTANT_FIRE_TEST_DIR"]) / "distant-fire-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_map", "warmup_effects": 0}
deadline = time.monotonic() + 150
ready_at = ignited_at = first_active = None


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(report, indent=2), encoding="utf-8")
    pending.replace(output)


def finish(result, error=None):
    report.update(result=result, error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def find_pair(world, origin):
    cells = {}
    for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if component.get_world() != world:
            continue
        mesh = component.get_editor_property("static_mesh")
        if not mesh or mesh.get_name() != "SM_Grass":
            continue
        for index in component.get_instances_overlapping_sphere(origin, 1000, True):
            root = component.get_instance_transform(index, True).translation
            x, y = math.floor(root.x / 100), math.floor(root.y / 100)
            cells[x, y] = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, root.z)
    pairs = [(center, cells[x + 1, y]) for (x, y), center in cells.items()
             if x % 8 != 7 and (x + 1, y) in cells]
    assert pairs, "No adjacent grass cells in the same distant-effect tile"
    return min(pairs, key=lambda pair: u.MathLibrary.vector_distance(pair[0], origin))


def fire_components(world):
    return [component for component in u.ObjectIterator(u.NiagaraComponent)
            if component.get_world() == world and (asset := component.get_asset())
            and asset.get_name() == "NS_VegetationFire"]


def tick(_):
    global ready_at, ignited_at, first_active, grid, centers
    try:
        assert time.monotonic() < deadline, "Timed out"
        world = editor.get_game_world()
        controller = u.GameplayStatics.get_player_controller(world, 0) if world else None
        pawn = controller.get_controlled_pawn() if controller else None
        if not pawn:
            return True
        now = u.GameplayStatics.get_time_seconds(world)
        if ready_at is None:
            ready_at = now
        if now - ready_at < 5.0:
            return True
        if ignited_at is None:
            grid = next(obj for obj in u.ObjectIterator(u.RTPSVegetationGridSubsystem)
                        if obj.get_outer() == world)
            centers = find_pair(world, pawn.get_actor_location())
            aim = (centers[0] + centers[1]) * 0.5
            eye = aim + u.Vector(-4500, 0, 450)
            pawn.get_movement_component().set_movement_mode(u.MovementMode.MOVE_NONE)
            assert pawn.set_actor_location(eye, False, True), "Could not move test pawn"
            controller.set_control_rotation(u.MathLibrary.find_look_at_rotation(eye, aim))
            assert not fire_components(world), "A fire Niagara component existed before first ignition"
            for center in centers:
                for x, y in ((100, 0), (-100, 0), (0, 100), (0, -100)):
                    grid.set_cell_moisture(center + u.Vector(x, y, 0), 0.95)
            for center in centers:
                grid.set_cell_moisture(center, 0.05)
                assert grid.try_ignite_cell(center)
            ignited_at = now
            report["stage"] = "first_fire"
            write()
            return True

        elapsed = now - ignited_at
        effects = fire_components(world)
        active = [effect for effect in effects if effect.is_active()]
        if active and first_active is None:
            first_active = elapsed
            report["first_active_seconds"] = round(elapsed, 4)
            write()
        assert first_active is not None or elapsed <= 1.0, "First distant fire did not activate within a second"
        if elapsed < 0.9 or not active:
            return True

        assert all(grid.get_cell_at_location(cell).burning for cell in centers)
        effect, = active
        assert "DistantVegetationFire" in [str(tag) for tag in effect.get_editor_property("component_tags")]
        current_eye = pawn.get_actor_location()
        position = effect.get_world_location()
        distance = math.hypot(position.x - current_eye.x, position.y - current_eye.y) / 100
        assert distance > 35.0, distance
        rendered = bool(effect.was_recently_rendered(0.5))
        if not rendered and elapsed < 2.8:
            return True

        cache_lib = u.NiagaraSimCacheFunctionLibrary
        cache = cache_lib.capture_niagara_sim_cache_immediate(
            cache_lib.create_niagara_sim_cache(effect), u.NiagaraSimCacheCreateParameters(), effect)
        assert cache
        particles = {name: len(cache.read_vector_attribute("Velocity", name))
                     for name in ("Flame", "Smoke", "Embers")}
        report.update(distance_m=distance, burning_cells=2, active_distant_effects=len(active),
                      particles=particles, recently_rendered=rendered, observed_seconds=round(elapsed, 4))
        assert rendered, "Distant effect simulated but did not render in the viewport"
        assert particles["Flame"] > 0 and particles["Smoke"] > 0 and particles["Embers"] == 0, particles
        report["stage"] = "complete"
        return finish("PASS")
    except Exception:
        return finish("FAIL", traceback.format_exc())


try:
    write()
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.05)
except Exception:
    finish("FAIL", traceback.format_exc())
