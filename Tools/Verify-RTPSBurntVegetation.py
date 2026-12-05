"""Verify S10 in an editor launched with RTPS_BURNT_VEGETATION_TEST_DIR."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


output = Path(os.environ["RTPS_BURNT_VEGETATION_TEST_DIR"]) / "S10-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "material_graph", "burn_samples": []}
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
    return {"instances": s.instance_count, "fuel": s.fuel, "progress": s.burn_progress,
            "burning": s.burning, "burnt": s.burnt}


def blade_sample(component, index):
    transform = component.get_instance_transform(index, True)
    stride = component.get_editor_property("num_custom_data_floats")
    data = component.get_editor_property("per_instance_sm_custom_data")
    values = [data[index * stride + channel] if channel < stride else 0.0 for channel in range(3)]
    scale = transform.scale3d
    return {"scale": math.sqrt(scale.x ** 2 + scale.y ** 2 + scale.z ** 2),
            "custom_shape": values[:2], "burnt_channel": values[2]}


def tick(_):
    global ready_at, started, seed, neighbor, grid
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
        if started is None:
            report["stage"] = "ignition"
            grid = next(s for s in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if s.get_outer() == world)
            pos = pawn.get_actor_location()
            x, y = cell_key(pos)
            seed = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, pos.z)
            neighbor = seed + u.Vector(100, 0, 0)
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                grid.set_cell_moisture(seed + u.Vector(dx * 100, dy * 100, 0), 0.9)
            grid.set_cell_moisture(seed, 0.15)
            for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
                if component.get_world() != world or grass not in component.get_materials():
                    continue
                for index in component.get_instances_overlapping_sphere(seed, 240.0, True):
                    key = cell_key(component.get_instance_transform(index, True).translation)
                    if key == (x, y):
                        samples.setdefault("seed", (component, index))
                    elif key == (x + 1, y):
                        samples.setdefault("neighbor", (component, index))
                    if len(samples) == 2:
                        break
                if len(samples) == 2:
                    break
            assert len(samples) == 2, "Missing source and control instances"
            report["before"] = observe(grid, seed)
            report["blades_before"] = {k: blade_sample(*v) for k, v in samples.items()}
            assert grid.try_ignite_cell(seed), "Dry cell did not ignite"
            started = now
            report["stage"] = "fuel_and_progress"
            write()
            return True

        state = observe(grid, seed)
        previous = report["burn_samples"][-1] if report["burn_samples"] else report["before"]
        assert state["progress"] >= previous["progress"] and state["fuel"] <= previous["fuel"]
        report["burn_samples"].append(state)
        if not state["burnt"]:
            assert now - started < 8.0, "Fuel depletion did not mark the cell burnt"
            return True
        report["after"] = state
        assert state["fuel"] == 0.0 and state["progress"] == 1.0 and not state["burning"]
        assert any(0.0 < s["progress"] < 1.0 for s in report["burn_samples"])
        report["stage"] = "burnt_appearance"
        report["blades_after"] = {k: blade_sample(*v) for k, v in samples.items()}
        source = report["blades_after"]["seed"]
        initial = report["blades_before"]["seed"]
        report["burnt_scale_ratio"] = source["scale"] / initial["scale"]
        assert math.isclose(report["burnt_scale_ratio"], 0.35, abs_tol=0.001)
        assert source["burnt_channel"] == 1.0 and source["custom_shape"] == initial["custom_shape"]
        assert report["blades_after"]["neighbor"] == report["blades_before"]["neighbor"]
        report["stage"] = "reignition"
        grid.set_cell_moisture(seed, 0.0)
        report["reignited"] = grid.try_ignite_cell(seed)
        assert not report["reignited"] and observe(grid, seed) == state
        report["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    grass = u.load_asset("/Game/Materials/M_Grass3")
    report["burnt_material_tint"] = check_tint(grass)
    report["stage"] = "load_level"
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    report["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.10)
except Exception:
    finish(False, traceback.format_exc())
