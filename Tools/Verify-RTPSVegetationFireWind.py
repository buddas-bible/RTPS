"""Measure directional grass ignition in BezierGrassTest PIE."""
import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


output = Path(os.environ["RTPS_FIRE_WIND_TEST_DIR"]) / "fire-wind-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
directions = {"positive_x": (1, 0), "negative_x": (-1, 0),
              "positive_y": (0, 1), "negative_y": (0, -1)}
cases = [("wind_x", 1, 0, 1), ("wind_y", 0, 1, 1), ("calm", 0, 1, 0)]
report = {"result": "RUNNING", "stage": "load_level", "cases": {}}
ready_at = ignited_at = None
deadline = time.monotonic() + 180
case_index = 0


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


def choose_centers(world, grid, origin):
    grass = set()
    for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if component.get_world() != world:
            continue
        mesh = component.get_editor_property("static_mesh")
        if not mesh or mesh.get_name() != "SM_Grass":
            continue
        for index in component.get_instances_overlapping_sphere(origin, 1800.0, True):
            root = component.get_instance_transform(index, True).translation
            grass.add((math.floor(root.x / 100), math.floor(root.y / 100)))

    def location(x, y):
        return u.Vector((x + 0.5) * 100, (y + 0.5) * 100, origin.z)

    centers = []
    for x, y in sorted(grass):
        offsets = [(0, 0), *directions.values()]
        if any((x + dx, y + dy) not in grass for dx, dy in offsets):
            continue
        if any(max(abs(x - px), abs(y - py)) < 5 for px, py in centers):
            continue
        if any(grid.get_cell_at_location(location(x + dx, y + dy)).instance_count == 0
               for dx, dy in offsets):
            continue
        centers.append((x, y))
        if len(centers) == len(cases):
            return centers, location
    raise AssertionError("Could not find three separated grass crosses")


def check_results():
    results = {name: row["first_burning_seconds"] for name, row in report["cases"].items()}
    for name, downwind, upwind, crosswind in (
            ("wind_x", "positive_x", "negative_x", ("positive_y", "negative_y")),
            ("wind_y", "positive_y", "negative_y", ("positive_x", "negative_x"))):
        row = results[name]
        for side in crosswind:
            assert row[downwind] + 0.2 < row[side] < row[upwind] - 0.2, row
        assert abs(row[downwind] - 2.25) <= 0.3 and abs(row[upwind] - 3.25) <= 0.3, row
    calm = list(results["calm"].values())
    assert max(calm) - min(calm) <= 0.05 and all(abs(t - 2.75) <= 0.3 for t in calm), calm


def tick(_):
    global ready_at, ignited_at, case_index, centers, location, targets
    try:
        assert time.monotonic() < deadline, "Timed out waiting for direction measurements"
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
        grid = next(obj for obj in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if obj.get_outer() == world)
        name, wx, wy, strength = cases[case_index]
        if ignited_at is None:
            if case_index == 0:
                centers, location = choose_centers(world, grid, pawn.get_actor_location())
            x, y = centers[case_index]
            for dx in range(-2, 3):
                for dy in range(-2, 3):
                    grid.set_cell_moisture(location(x + dx, y + dy), 0.9)
            seed = location(x, y)
            targets = {side: location(x + dx, y + dy) for side, (dx, dy) in directions.items()}
            for cell in (seed, *targets.values()):
                grid.set_cell_moisture(cell, 0.05)
            u.MaterialLibrary.set_vector_parameter_value(world, wind, "WindDirection",
                                                               u.LinearColor(wx, wy, 0, 1))
            u.MaterialLibrary.set_scalar_parameter_value(world, wind, "WindStrength", strength)
            applied = u.MaterialLibrary.get_vector_parameter_value(world, wind, "WindDirection")
            assert abs(applied.r - wx) < 1e-5 and abs(applied.g - wy) < 1e-5, applied
            assert abs(u.MaterialLibrary.get_scalar_parameter_value(world, wind, "WindStrength")
                       - strength) < 1e-5
            report["stage"] = name
            report["cases"][name] = {"seed_xy": [x, y], "direction": [wx, wy],
                                     "strength": strength, "first_burning_seconds": {}}
            assert grid.try_ignite_cell(seed)
            ignited_at = now
            write()
            return True

        elapsed = now - ignited_at
        observed = report["cases"][name]["first_burning_seconds"]
        for side, cell in targets.items():
            if side not in observed and grid.get_cell_at_location(cell).burning:
                observed[side] = round(elapsed, 4)
                write()
        assert elapsed < 3.7 or len(observed) == len(targets), observed
        # Let the old cross finish burning before changing the shared wind.
        if elapsed >= 7.6:
            case_index += 1
            ignited_at = None
            if case_index == len(cases):
                check_results()
                report["stage"] = "complete"
                return finish(True)
        return True
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    wind = u.load_asset("/Game/Materials/MPC_Wind")
    assert wind and levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.01)
except Exception:
    finish(False, traceback.format_exc())
