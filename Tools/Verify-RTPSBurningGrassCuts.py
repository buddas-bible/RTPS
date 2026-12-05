"""Run S12 with RTPS_BURNING_CUT_TEST_DIR and -RTPSGrassCutJson=<dir>/cuts.jsonl."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_BURNING_CUT_TEST_DIR"])
output = folder / "S12-result.json"
cuts = folder / "cuts.jsonl"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "material_graph"}
deadline = time.monotonic() + 240
ready_at = None
phase = "setup"


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(report, indent=2), encoding="utf-8")
    pending.replace(output)


def finish(success, error=None):
    report.update(result="PASS" if success else "FAIL", error=error)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def cell_key(x, y):
    return math.floor(x / 100), math.floor(y / 100)


def snapshot():
    cell = grid.get_cell_at_location(seed)
    return {"fuel": cell.fuel, "stump_fuel": cell.stump_fuel, "stumps": cell.stump_count,
            "progress": cell.burn_progress, "burning": cell.burning, "stumps_burning": cell.stumps_burning,
            "burnt": cell.burnt}


def effects(world):
    return {obj.get_path_name(): obj for obj in u.ObjectIterator(u.NiagaraComponent)
            if obj.get_world() == world and obj.get_asset() == pieces and obj.is_active()}


def press(world, controller):
    u.SystemLibrary.execute_console_command(world, "Input.+key F 1", controller)


def capture(component):
    lib = u.NiagaraSimCacheFunctionLibrary
    cache = lib.create_niagara_sim_cache(component)
    cache = lib.capture_niagara_sim_cache_immediate(cache, u.NiagaraSimCacheCreateParameters(), component)
    if not cache:
        return [], []
    return [cache.read_vector4_attribute(name, "SimpleSpriteBurst")
            for name in ("DynamicMaterialParameter1", "DynamicMaterialParameter2")]


def keys(entries):
    return {(entry["component"], entry["instance_index"]) for entry in entries}


def verify_particles(entries, curve, moisture):
    assert len(curve) == len(moisture) == len(entries)
    fuel_error = moisture_error = 0.0
    for entry, fuel_sample, moisture_sample in zip(entries, curve, moisture):
        assert (fuel_sample.w > 0) == entry["piece_ignited"]
        fuel_error = max(fuel_error, abs(abs(fuel_sample.w) - entry["piece_fuel"]))
        moisture_error = max(moisture_error, abs(moisture_sample.w - entry["moisture"]))
    assert max(fuel_error, moisture_error) < 0.0001
    return {"particles": len(curve), "burning": sum(value.w > 0 for value in curve),
            "moisture_values": sorted({round(value.w, 4) for value in moisture}),
            "fuel_error": fuel_error, "moisture_error": moisture_error}


def tick(_):
    global ready_at, phase, grid, seed, seed_key, previous_effects, cold_keys, repeat_record_index, expected_duplicates
    try:
        assert time.monotonic() < deadline, "Timed out waiting for S12"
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
        u.SystemLibrary.execute_console_command(world, "Input.-key F", controller)
        records = [json.loads(line) for line in cuts.read_text(encoding="utf-8").splitlines()] if cuts.exists() else []
        waves = [record for record in records if record["captured"] > 0]
        if phase == "setup":
            grid = next(obj for obj in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if obj.get_outer() == world)
            pos = pawn.get_actor_location()
            seed_key = x, y = cell_key(pos.x, pos.y)
            seed = u.Vector((x + 0.5) * 100, (y + 0.5) * 100, pos.z)
            assert pawn.set_actor_location(seed - u.Vector(110, 0, 0), False, True)
            for dx in range(-2, 3):
                for dy in range(-2, 3):
                    grid.set_cell_moisture(seed + u.Vector(dx * 100, dy * 100, 0), 0.9)
            grid.set_cell_moisture(seed, 0.15)
            report["before_cold_cut"] = snapshot()
            previous_effects = set(effects(world))
            phase = report["stage"] = "cold_cut"
            press(world, controller)
            write()
            return True
        if phase in ("cold_cut", "hot_cut"):
            hot = phase == "hot_cut"
            index = int(hot)
            if len(waves) <= index:
                return True
            particles = effects(world)
            spawned = set(particles) - previous_effects
            if not spawned:
                return True
            path, = spawned
            curve, moisture = capture(particles[path])
            if not curve:
                return True
            wave = waves[index]
            entries = wave["instances"]
            assert entries and len(keys(entries)) == len(entries)
            seed_entries = [e for e in entries if cell_key(*e["root"][:2]) == seed_key]
            assert seed_entries and all(e["piece_ignited"] == hot for e in seed_entries)
            assert all(not e["piece_ignited"] and math.isclose(e["moisture"], 0.9, abs_tol=0.0001)
                       for e in entries if cell_key(*e["root"][:2]) != seed_key)
            assert all(math.isclose(e["moisture"], 0.15, abs_tol=0.0001) for e in seed_entries)
            fuel_fractions = [e["piece_fuel"] + e["stump_fuel"] for e in seed_entries]
            assert max(fuel_fractions) - min(fuel_fractions) < 0.0001
            fraction = fuel_fractions[0]
            if hot:
                assert 0.0 < fraction < 1.0
            else:
                assert math.isclose(fraction, 1.0, abs_tol=0.0001)
            assert all(math.isclose(e["piece_fuel"], (1.0 - e["cut_t"]) * fraction, abs_tol=0.0001)
                       for e in seed_entries)
            after = snapshot()
            before = report["before_hot_cut" if hot else "before_cold_cut"]
            transfer = sum(e["piece_fuel"] for e in seed_entries)
            raw_difference = before["fuel"] / (1 - before["progress"]) - after["fuel"] / (1 - after["progress"])
            error = abs(raw_difference * fraction - transfer)
            assert error < 0.003, (raw_difference, fraction, transfer)
            report[phase] = {"after": after, "fuel_fraction": fraction, "fuel_transferred": transfer,
                             "fuel_balance_error": error, "duplicates": wave["duplicates_skipped"],
                             "niagara": verify_particles(entries, curve, moisture)}
            if not hot:
                assert not after["stumps_burning"] and after["stump_fuel"] > 0
                cold_keys = keys(entries)
                assert grid.try_ignite_cell(seed)
                report["stump_ignition"] = snapshot()
                assert report["stump_ignition"]["stumps_burning"]
                report["duplicate_ignition_blocked"] = not grid.try_ignite_cell(seed)
                assert report["duplicate_ignition_blocked"]
                phase = report["stage"] = "wait_for_partial_burn"
            else:
                assert keys(entries).isdisjoint(cold_keys)
                overlap = sum(math.dist(e["root"][:2], wave["center"][:2]) <= wave["radius_cm"]
                              for e in waves[0]["instances"])
                assert 0 < overlap == wave["duplicates_skipped"]
                assert 0 < len(seed_entries) < len(entries)
                assert after["stumps_burning"] and after["stumps"] > before["stumps"]
                expected_duplicates = overlap + len(entries)
                repeat_record_index = len(records)
                previous_effects = set(particles)
                phase = report["stage"] = "repeat_cut"
                press(world, controller)
            write()
            return True
        if phase == "wait_for_partial_burn":
            before = snapshot()
            if before["progress"] >= 0.18:
                assert before["stumps_burning"]
                report["before_hot_cut"] = before
                assert pawn.set_actor_location(seed, False, True)
                previous_effects = set(effects(world))
                phase = report["stage"] = "hot_cut"
                press(world, controller)
                write()
            return True
        if phase == "repeat_cut":
            if len(records) <= repeat_record_index:
                return True
            third = records[repeat_record_index]
            assert third["captured"] == 0 and third["duplicates_skipped"] == expected_duplicates
            assert not set(effects(world)) - previous_effects
            report["repeat_cut"] = {"captured": third["captured"], "duplicates_skipped": third["duplicates_skipped"]}
            phase = report["stage"] = "burnout"
            write()
            return True
        after = snapshot()
        if after["burning"]:
            return True
        assert after["burnt"] and after["fuel"] == after["stump_fuel"] == 0 and not after["stumps_burning"]
        report["burnout"] = after
        report["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    interaction = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    pieces = u.load_asset("/Game/Materials/NS_GrassCutPieces")
    material = u.load_asset("/Game/Materials/M_GrassCutPiece")
    lib = u.MaterialEditingLibrary
    heat = lib.get_material_property_input_node(material, u.MaterialProperty.MP_EMISSIVE_COLOR)
    char = lib.get_material_property_input_node(material, u.MaterialProperty.MP_BASE_COLOR)
    assert heat.get_editor_property("description") == "Cut grass ember glow"
    assert char.get_editor_property("description") == "Cut grass char color"
    fuel, age = lib.get_inputs_for_material_expression(material, heat)
    assert fuel.get_editor_property("parameter_index") == 1 and isinstance(age, u.MaterialExpressionParticleRelativeTime)
    report["stage"] = "load_level"
    assert interaction and pieces and levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    report["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.05)
except Exception:
    finish(False, traceback.format_exc())
