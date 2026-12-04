"""Run with ExecutePythonScript, RTPS_VEGETATION_GRID_TEST_DIR and RTPSGrassCutJson."""

import json
import math
import os
import time
import traceback
from collections import Counter
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_VEGETATION_GRID_TEST_DIR"])
output = folder / "S08-result.json"
cuts = folder / "cuts.jsonl"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
state = {"result": "RUNNING", "stage": "load_level"}
deadline = time.monotonic() + 170
ready_at = None
pressed = None
cells = {}
before = {}
cut_counts = Counter()
stump_fuel = Counter()


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(state, indent=2), encoding="utf-8")
    pending.replace(output)


def finish(passed, error=None):
    state.update(result="PASS" if passed else "FAIL", error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def key(x, y):
    return math.floor(x / 100), math.floor(y / 100)


def observation(grid, pos):
    cell = grid.get_cell_at_location(pos)
    return {"xy": [cell.coordinates.x, cell.coordinates.y], "instances": cell.instance_count,
            "stumps": cell.stump_count, "fuel": cell.fuel, "moisture": cell.moisture}


def observations(grid):
    return {cell: observation(grid, pos) for cell, pos in cells.items()}


def observe_particles(world, grid, cut):
    lib = u.NiagaraSimCacheFunctionLibrary
    for component in u.ObjectIterator(u.NiagaraComponent):
        if component.get_world() != world or component.get_asset() != effect_asset or not component.is_active():
            continue
        cache = lib.create_niagara_sim_cache(component)
        cache = lib.capture_niagara_sim_cache_immediate(cache, u.NiagaraSimCacheCreateParameters(), component)
        if not cache:
            continue
        values = cache.read_vector4_attribute("DynamicMaterialParameter2", "SimpleSpriteBurst")
        if not values:
            continue
        expected = [observation(grid, u.Vector(*p["root"]))["moisture"] for p in cut["instances"]]
        assert len(values) == len(expected), "Particle count differs from the cut"
        assert all(abs(value.w - moisture) < 0.00001 for value, moisture in zip(values, expected))
        state["particle_moisture_counts"] = dict(sorted(Counter(round(value.w, 2) for value in values).items()))
        assert len(state["particle_moisture_counts"]) >= 2, "The cut must include two moisture states"
        return True
    return False


def tick(_):
    global ready_at, pressed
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
        if now - ready_at < 5:
            return True
        grid = next((instance for instance in u.ObjectIterator(u.RTPSVegetationGridSubsystem)
                     if instance.get_outer() == world), None)
        assert grid, "Vegetation grid subsystem unavailable"
        if pressed is None:
            state["stage"] = "before_cut"
            center = pawn.get_actor_location()
            cx, cy = key(center.x, center.y)
            for x in range(cx - 2, cx + 3):
                for y in range(cy - 2, cy + 3):
                    cells[x, y] = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, center.z)
            u.MaterialLibrary.set_scalar_parameter_value(world, interaction, "Moisture", 0.75)
            grid.set_cell_moisture(center, 0.25)
            before.update(observations(grid))
            assert all(tuple(sample["xy"]) == cell for cell, sample in before.items())
            assert any(v["instances"] > 0 for v in before.values())
            assert all(v["stumps"] == 0 and v["fuel"] == v["instances"] for v in before.values())
            assert before[cx, cy]["moisture"] == 0.25
            assert all(v["moisture"] == 0.75 for cell, v in before.items() if cell != (cx, cy))
            empty = observation(grid, u.Vector(-1000001, -1000001, center.z))
            assert empty["xy"] == [-10001, -10001] and empty["instances"] == empty["fuel"] == 0
            state["empty_cell"] = empty
            state["before"] = list(before.values())
            grid.draw_cell(center, 2.0)
            state["stage"] = "f_cut"
            u.SystemLibrary.execute_console_command(world, "Input.+key F 1", controller)
            pressed = now
            write()
            return True

        u.SystemLibrary.execute_console_command(world, "Input.-key F", controller)
        if "after_cut" not in state:
            records = [record for line in cuts.read_text(encoding="utf-8").splitlines()
                       if (record := json.loads(line))["captured"]] if cuts.exists() else []
            assert now - pressed < 3.0, "No cut and particle data before stump fade"
            if not records:
                return True
            cut = records[0]
            if state["stage"] != "particle_moisture":
                state["stage"] = "particle_moisture"
                write()
            if not observe_particles(world, grid, cut):
                return True
            state["stage"] = "after_cut"
            for piece in cut["instances"]:
                cell = key(*piece["root"][:2])
                cut_counts[cell] += 1
                stump_fuel[cell] += piece["cut_t"]
            after = observations(grid)
            state["after_cut"] = list(after.values())
            state["captured"] = cut["captured"]
            for cell, actual in after.items():
                assert actual["instances"] == before[cell]["instances"]
                assert actual["stumps"] == cut_counts[cell], (cell, actual, cut_counts[cell])
                expected = before[cell]["fuel"] - cut_counts[cell] + stump_fuel[cell]
                assert abs(actual["fuel"] - expected) < 0.002, (cell, actual["fuel"], expected)
                assert actual["moisture"] == before[cell]["moisture"]
            state["stage"] = "wait_for_removal"
            write()
        if now - pressed < 4.6:
            return True

        state["stage"] = "after_removal"
        after = observations(grid)
        if any(cell["stumps"] for cell in after.values()) and now - pressed < 8.0:
            return True
        state["after_removal"] = list(after.values())
        for cell, actual in after.items():
            expected = before[cell]["instances"] - cut_counts[cell]
            assert actual["instances"] == expected and actual["fuel"] == expected, (cell, actual, expected)
            assert actual["stumps"] == 0 and actual["moisture"] == before[cell]["moisture"]
        state["removed"] = sum(v["instances"] for v in before.values()) - sum(v["instances"] for v in after.values())
        assert state["removed"] == state["captured"]
        state["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    assert not cuts.exists(), "Use a fresh result directory"
    interaction = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    effect_asset = u.load_asset("/Game/Materials/NS_GrassCutPieces")
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    state["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.05)
except Exception:
    finish(False, traceback.format_exc())
