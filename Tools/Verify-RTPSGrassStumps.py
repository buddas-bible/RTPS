"""Run with ExecutePythonScript and RTPSGrassCutJson/RTPSGrassStumpJson in a fresh test directory."""

import json
import math
import os
import time
import traceback
from collections import Counter
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_GRASS_STUMP_TEST_DIR"])
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
report = {"result": "RUNNING", "stage": "load_level"}
deadline = time.monotonic() + 180
ready_at = None
first_press = None
second_press = None
waves = []
read_count = 0
components = {}
initial_counts = {}
original_transforms = {}


def write():
    temporary = folder / "S06-result.tmp"
    temporary.write_text(json.dumps(report, indent=2), encoding="utf-8")
    temporary.replace(folder / "S06-result.json")


def finish(passed, message=None):
    report.update(result="PASS" if passed else "FAIL", error=message)
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def lines(name):
    path = folder / name
    return [json.loads(line) for line in path.read_text(encoding="utf-8").splitlines()] if path.exists() else []


def press(world, controller):
    u.SystemLibrary.execute_console_command(world, "Input.+key F 1", controller)


def track(wave, world):
    for component in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if component.get_world() == world:
            components[component.get_path_name()] = component
    for entry in wave["instances"]:
        name, index = entry["component"], entry["instance_index"]
        component = components[name]
        if name not in original_transforms:
            initial_counts[name] = component.get_instance_count()
            original_transforms[name] = Counter(key(component.get_instance_transform(i, True))
                                                for i in range(initial_counts[name]))
        assert key(component.get_instance_transform(index, True)) == tuple(round(x, 2) for x in entry["root"])


def key(transform):
    return tuple(round(value, 2) for value in (transform.translation.x, transform.translation.y, transform.translation.z))


def current_scale(entry):
    scale = components[entry["component"]].get_instance_transform(entry["instance_index"], True).scale3d
    return math.dist((0, 0, 0), (scale.x, scale.y, scale.z)) / math.dist((0, 0, 0), entry["scale"])


def tick(_):
    global ready_at, first_press, second_press, read_count
    try:
        assert time.monotonic() < deadline, "Timed out waiting for stump verification"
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
        if first_press is None:
            report["stage"] = "first_cut"
            first_press = now
            press(world, controller)
            write()
            return True
        if len(waves) < 2:
            u.SystemLibrary.execute_console_command(world, "Input.-key F", controller)
            cuts = lines("cuts.jsonl")
            for wave in cuts[read_count:]:
                if wave["captured"] == 0:
                    continue
                track(wave, world)
                waves.append(wave)
                report["cuts"] = [w["captured"] for w in waves]
                write()
            read_count = len(cuts)
            if len(waves) == 1 and second_press is None and now - first_press >= 0.8:
                report["stage"] = "second_cut"
                location = pawn.get_actor_location() + u.Vector(85, 0, 0)
                assert pawn.set_actor_location(location, False, True), "Could not position the second cut"
                press(world, controller)
                second_press = now
                write()
            return True

        elapsed = now - first_press
        if "held_scale_fraction" not in report and elapsed >= 2.0:
            report["stage"] = "hold"
            ratio = current_scale(waves[0]["instances"][0])
            assert abs(ratio - 1.0) < 0.001, "Stumps shrank before the hold elapsed"
            report["held_scale_fraction"] = ratio
            write()
        if "fade_scale_fraction" not in report and 3.25 <= elapsed < 4.0:
            report["stage"] = "fade"
            ratio = current_scale(waves[0]["instances"][0])
            if 0.01 < ratio < 0.95:
                report["fade_scale_fraction"] = ratio
                write()
        if now - second_press < 4.5:
            return True

        report["stage"] = "remove"
        assert "held_scale_fraction" in report and "fade_scale_fraction" in report
        removed_roots = {}
        for wave in waves:
            for entry in wave["instances"]:
                removed_roots.setdefault(entry["component"], Counter())[tuple(round(x, 2) for x in entry["root"])] += 1
        expected_count = sum(w["captured"] for w in waves)
        records = lines("removals.jsonl")
        report["removal_batches"] = records
        report["removed"] = sum(r["before"] - r["after"] for r in records)
        if report["removed"] < expected_count and now - second_press < 8.0:
            return True
        report["max_remove_batch_ms"] = max((r["remove_ms"] for r in records), default=0.0)
        report["total_remove_ms"] = sum(r["remove_ms"] for r in records)
        tick_times = Counter()
        for record in records:
            tick_times[record["world_seconds"]] += record["remove_ms"]
        report["max_remove_tick_ms"] = max(tick_times.values(), default=0.0)
        assert report["removed"] == expected_count, "Batch removal count differs from the cut count"
        for name, expected in removed_roots.items():
            component = components[name]
            after = Counter(key(component.get_instance_transform(i, True))
                            for i in range(component.get_instance_count()))
            assert after == original_transforms[name] - expected, "A cut root survived or an unrelated root was removed"
        report["instance_count_before"] = sum(initial_counts.values())
        report["instance_count_after"] = sum(components[name].get_instance_count() for name in initial_counts)
        report["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    assert not (folder / "cuts.jsonl").exists() and not (folder / "removals.jsonl").exists()
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    report["stage"] = "wait_for_pawn"
    write()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.08)
except Exception:
    finish(False, traceback.format_exc())
