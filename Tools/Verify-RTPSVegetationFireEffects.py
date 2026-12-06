"""Run S11 in the editor with RTPS_FIRE_EFFECT_TEST_DIR set."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


output = Path(os.environ["RTPS_FIRE_EFFECT_TEST_DIR"]) / "S11-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_assets", "wind_samples": []}
deadline = time.monotonic() + 240
ready_at = None
ignited_at = None
wind_cases = ((0.65, 1, 0, 1), (1.50, 0, 1, 1), (2.35, 0, 1, 0))
case_index = 0
wind_applied_at = None
emitters = ("Flame", "Smoke", "Embers")


def write():
    temp = output.with_suffix(".tmp")
    temp.write_text(json.dumps(report, indent=2), encoding="utf-8")
    temp.replace(output)


def finish(success, error=None):
    report.update(result="PASS" if success else "FAIL", error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def cell_key(position):
    return math.floor(position.x / 100), math.floor(position.y / 100)


def components(world, cls):
    return [obj for obj in u.ObjectIterator(cls) if obj.get_world() == world]


def scale_length(component, index):
    scale = component.get_instance_transform(index, True).scale3d
    return math.hypot(scale.x, scale.y, scale.z)


def fire_effects(world):
    return [obj for obj in components(world, u.NiagaraComponent) if obj.get_asset() == fire and obj.is_active()]


def decals(world):
    return [obj for obj in components(world, u.DecalComponent)
            if isinstance(material := obj.get_decal_material(), u.MaterialInstanceDynamic)
            and material.get_editor_property("parent") == ground]


def measure(effect):
    lib = u.NiagaraSimCacheFunctionLibrary
    cache = lib.create_niagara_sim_cache(effect)
    cache = lib.capture_niagara_sim_cache_immediate(cache, u.NiagaraSimCacheCreateParameters(), effect)
    assert cache, "Could not capture live fire particles"
    results = {}
    for name in emitters:
        velocities = cache.read_vector_attribute("Velocity", name)
        colors = cache.read_color_attribute("Color", name)
        assert velocities and len(colors) == len(velocities), f"No live particles for {name}"
        count = len(velocities)
        velocity = [sum(getattr(v, axis) for v in velocities) / count for axis in ("x", "y", "z")]
        results[name] = {"count": count, "velocity": velocity, "color": [colors[0].r, colors[0].g, colors[0].b]}
    return results


def tick(_):
    global ready_at, ignited_at, case_index, wind_applied_at, seed, neighbor, grid, sample
    try:
        assert time.monotonic() < deadline, "Timed out waiting for fire visuals"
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
            report["stage"] = "ignite"
            grid = next(obj for obj in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if obj.get_outer() == world)
            pos = pawn.get_actor_location()
            x, y = cell_key(pos)
            seed = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, pos.z)
            neighbor = seed + u.Vector(100, 0, 0)
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                grid.set_cell_moisture(seed + u.Vector(dx * 100, dy * 100, 0), 0.9)
            grid.set_cell_moisture(seed, 0.1)
            sample = next((obj, index, scale_length(obj, index))
                          for obj in components(world, u.InstancedStaticMeshComponent) if obj.get_material(0) == grass
                          for index in obj.get_instances_overlapping_sphere(seed, 240.0, True)
                          if cell_key(obj.get_instance_transform(index, True).translation) == (x, y))
            assert not grid.try_ignite_cell(neighbor)
            assert not fire_effects(world) and not decals(world)
            assert grid.try_ignite_cell(seed)
            ignited_at = now
            write()
            return True

        cell = grid.get_cell_at_location(seed)
        if case_index < len(wind_cases):
            report["stage"] = "particles_and_wind"
            when, x, y, strength = wind_cases[case_index]
            if wind_applied_at is None and now - ignited_at >= when - 0.45:
                u.MaterialLibrary.set_vector_parameter_value(world, wind, "WindDirection", u.LinearColor(x, y, 0, 1))
                u.MaterialLibrary.set_scalar_parameter_value(world, wind, "WindStrength", strength)
                wind_applied_at = now
            if wind_applied_at is None or now - wind_applied_at < 0.45:
                return True
            assert cell.burning and not cell.burnt
            effect, = fire_effects(world)
            assert cell_key(effect.get_world_location()) == cell_key(seed)
            intensity, valid = effect.get_variable_float("User.FireIntensity")
            assert valid and math.isclose(intensity, min(cell.fuel / 32, 1.0) * (1 - cell.burn_progress) * 0.9,
                                          abs_tol=0.03)
            samples = measure(effect)
            assert all(v["velocity"][2] > 0 for v in samples.values())
            for name in ("Flame", "Smoke"):
                vx, vy, _ = samples[name]["velocity"]
                assert math.dist((vx, vy), (110 * x * strength, 110 * y * strength)) < 5, (name, vx, vy)
            report["wind_samples"].append({"wind": [x, y, strength], "intensity": intensity, "fuel": cell.fuel,
                                           "emitters": samples})
            write()
            case_index += 1
            wind_applied_at = None
            return True

        report["stage"] = "burnout"
        if cell.burning:
            return True
        assert cell.burnt and cell.fuel == 0 and cell.burn_progress == 1
        assert not fire_effects(world), "The active effect outlived the burning cell"
        assert report["wind_samples"][0]["intensity"] > report["wind_samples"][-1]["intensity"] > 0
        assert (report["wind_samples"][-1]["emitters"]["Flame"]["count"]
                < report["wind_samples"][0]["emitters"]["Flame"]["count"]), "Flame count did not decline"
        scorch = decals(world)
        assert scorch and any(abs(obj.get_world_location().x - seed.x) <= 400.0
                              and abs(obj.get_world_location().y - seed.y) <= 400.0 for obj in scorch)
        component, index, initial_scale = sample
        ratio = scale_length(component, index) / initial_scale
        stride = component.get_editor_property("num_custom_data_floats")
        channel = component.get_editor_property("per_instance_sm_custom_data")[stride * index + 2]
        assert math.isclose(ratio, 0.35, abs_tol=0.001) and channel == 1
        grid.set_cell_moisture(seed, 0.0)
        assert not grid.try_ignite_cell(seed) and not fire_effects(world) and decals(world) == scorch
        report["burnout"] = {"fuel": cell.fuel, "progress": cell.burn_progress, "burning": cell.burning,
                             "burnt": cell.burnt, "scorch_count": len(scorch), "grass_scale_ratio": ratio,
                             "grass_burnt_channel": channel, "reignited": False}
        report["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    fire = u.load_asset("/Game/Materials/VegetationFire/NS_VegetationFire")
    ground = u.load_asset("/Game/Materials/VegetationFire/M_BurntGround")
    grass = u.load_asset("/Game/Materials/M_Grass3")
    wind = u.load_asset("/Game/Materials/MPC_Wind")
    assert fire and ground and grass and wind
    assert ground.get_editor_property("material_domain") == u.MaterialDomain.MD_DEFERRED_DECAL
    report["stage"] = "load_level"
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    report["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.05)
except Exception:
    finish(False, traceback.format_exc())
