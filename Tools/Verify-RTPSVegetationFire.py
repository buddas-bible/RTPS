"""Run in the verification editor with RTPS_VEGETATION_FIRE_TEST_DIR set."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_VEGETATION_FIRE_TEST_DIR"])
output = folder / "S09-result.json"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_level", "samples": []}
deadline = time.monotonic() + 180
ready_at = None
ignited_at = None
last_sample_at = -1.0
locations = {}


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


def observe(grid):
    cells = {}
    for name, location in locations.items():
        state = grid.get_cell_at_location(location)
        cells[name] = {"xy": [state.coordinates.x, state.coordinates.y], "instances": state.instance_count,
                       "fuel": state.fuel, "moisture": state.moisture, "burning": state.burning,
                       "burnt": state.burnt}
    return cells


def prepare(grid, position):
    cx, cy = math.floor(position.x / 100), math.floor(position.y / 100)

    def cell(x, y):
        return u.Vector((cx + x + 0.5) * 100, (cy + y + 0.5) * 100, position.z)

    # Bound the test to the intended chain, so a dry cell cannot bypass the wet barrier.
    for x in range(-3, 4):
        for y in range(-2, 4):
            grid.set_cell_moisture(cell(x, y), 0.9)
    locations.update(seed=cell(0, 0), dry_neighbor=cell(1, 0), dry_second_hop=cell(2, 0),
                     wet_neighbor=cell(0, 1), dry_behind_wet=cell(0, 2),
                     empty=u.Vector(-1000001, -1000001, position.z))
    for name in ("seed", "dry_neighbor", "dry_second_hop", "dry_behind_wet", "empty"):
        grid.set_cell_moisture(locations[name], 0.15)
    report["before"] = observe(grid)
    assert all(not state["burning"] for state in report["before"].values())
    assert all(state["instances"] > 0 and state["fuel"] > 0
               for name, state in report["before"].items() if name != "empty")
    assert report["before"]["empty"]["instances"] == report["before"]["empty"]["fuel"] == 0


def tick(_):
    global ready_at, ignited_at, last_sample_at
    try:
        assert time.monotonic() < deadline, "Timed out waiting for fire verification"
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
        grid = next((instance for instance in u.ObjectIterator(u.RTPSVegetationGridSubsystem)
                     if instance.get_outer() == world), None)
        assert grid
        if ignited_at is None:
            report["stage"] = "ignition"
            prepare(grid, pawn.get_actor_location())
            report["ignition"] = {name: grid.try_ignite_cell(locations[name])
                                  for name in ("empty", "seed")}
            assert report["ignition"] == {"empty": False, "seed": True}
            report["after_ignition"] = observe(grid)
            assert [name for name, s in report["after_ignition"].items() if s["burning"]] == ["seed"]
            ignited_at = now
            report["stage"] = "spread"
            write()
            return True
        elapsed = now - ignited_at
        if elapsed - last_sample_at < 0.20:
            return True
        last_sample_at = elapsed
        cells = observe(grid)
        report["samples"].append({"seconds": elapsed, "cells": cells})
        for name in ("dry_behind_wet", "empty"):
            assert not cells[name]["burning"] and cells[name]["fuel"] == report["before"][name]["fuel"], name
        if elapsed < 11.5:
            return True
        ignitions = {}
        for name in ("dry_neighbor", "dry_second_hop"):
            samples = [sample["seconds"] for sample in report["samples"] if sample["cells"][name]["burning"]]
            assert samples, f"{name} never ignited"
            ignitions[name] = samples[0]
        report["spread_observed_seconds"] = ignitions
        assert 1.45 <= ignitions["dry_neighbor"] < ignitions["dry_second_hop"]
        assert ignitions["dry_second_hop"] - ignitions["dry_neighbor"] >= 1.3
        report["stage"] = "fuel_consumption"
        for name in ("seed", "dry_neighbor", "dry_second_hop"):
            fuel = [report["before"][name]["fuel"]] + [sample["cells"][name]["fuel"] for sample in report["samples"]]
            assert all(next_value <= current for current, next_value in zip(fuel, fuel[1:]))
            assert any(0 < value < fuel[0] for value in fuel), "No sample of partial fuel consumption"
            assert not cells[name]["burning"] and fuel[-1] <= 0.0001, (name, cells[name])
        assert any(sample["cells"]["wet_neighbor"]["burning"] for sample in report["samples"])
        assert cells["wet_neighbor"]["burnt"] and not cells["wet_neighbor"]["burning"]
        assert cells["wet_neighbor"]["instances"] == report["before"]["wet_neighbor"]["instances"]
        report["after"] = cells
        report["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    report["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.05)
except Exception:
    finish(False, traceback.format_exc())
