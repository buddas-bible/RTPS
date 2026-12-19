"""Run with -ExecutePythonScript in the saved BezierGrassTest fire demo (rendering enabled)."""
import json
import math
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



editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
output = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "GrassPerf" / "FireState.json"
output.parent.mkdir(exist_ok=True, parents=True)
report = {"result": "RUNNING", "stage": "load", "screenshots": False}
points = {"normal": u.Vector(-350, 50, 100), "dry": u.Vector(-350, 550, 100),
          "strip": u.Vector(-350, -550, 100), "neighbor": u.Vector(-450, 550, 100)}
deadline = time.monotonic() + 180


def finish(error=None):
    report.update(result="FAIL" if error else "PASS", error=error)
    output.write_text(json.dumps(report, indent=2), encoding="utf-8")
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def key(pos):
    return math.floor(pos.x / 100), math.floor(pos.y / 100)


def roots(pos):
    for comp in components:
        for index in comp.get_instances_overlapping_sphere(pos, 220, True):
            root = comp.get_instance_transform(index, True).translation
            if key(root) == key(pos):
                yield comp, index, root


def sample(name):
    pos = points[name]
    state = grid.get_cell_at_location(pos)
    return {"logical": state.instance_count, "physical": sum(1 for _ in roots(pos)),
            "stumps": state.stump_count, "burnt": state.burnt, "fuel": state.fuel}


def tick(_):
    global grid, components, start, tex
    try:
        assert time.monotonic() < deadline, "PIE timeout"
        world = editor.get_game_world()
        pawn = u.GameplayStatics.get_player_pawn(world, 0) if world else None
        if not pawn:
            return True
        now = u.GameplayStatics.get_time_seconds(world)
        if now < 5:
            return True
        if report["stage"] == "load":
            report["stage"] = "binding"
            grid = next(g for g in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if g.get_outer() == world)
            components = [c for c in u.ObjectIterator(u.InstancedStaticMeshComponent)
                          if c.get_world() == world and (m := c.get_editor_property("static_mesh"))
                          and m.get_name() == "SM_Grass" and c.get_instance_count()]
            report["before"] = {k: sample(k) for k in points}
            textures = set()
            type_maps = set()
            for name, pos in points.items():
                before = report["before"][name]
                assert before["logical"] == before["physical"] > 0, before
                for comp in {c for c, _, _ in roots(pos)}:
                    mat = comp.get_material(0)
                    assert isinstance(mat, u.MaterialInstanceDynamic), mat
                    tex = mat.get_texture_parameter_value("GrassFireState")
                    assert tex and mat.get_scalar_parameter_value("GrassFireMapSize") == 2048
                    textures.add(tex.get_path_name())
                    type_maps.add(mat.get_texture_parameter_value("GrassTypeMap"))
            assert len(textures) == 1
            report["texture"] = textures.pop()
            report["stage"] = "grass_type_palette"
            assert len(type_maps) == 1 and None not in type_maps
            encoded = read_state(probe, world, type_maps.pop(), points)
            types = report["grass_types"] = {}
            for name, pos in points.items():
                sample_data = grid.get_grass_map_sample(pos)
                kind = sample_data.type.name.lower()
                value = round(255 * encoded[name])
                types[name] = dict(kind=kind, source=sample_data.source.name, texel=value)
                assert value == {"normal": 85, "dry": 170}[kind], types
            assert types["normal"]["kind"] == "normal" and types["dry"]["kind"] == "dry"
            report["stage"] = "ignite"
            assert grid.try_ignite_cell(points["normal"]) and grid.try_ignite_cell(points["dry"])
            start = now
        elif report["stage"] == "ignite" and grid.get_cell_at_location(points["dry"]).burnt:
            report["stage"] = "deferred_removal"
            dry = report["deferred"] = sample("dry")
            assert dry["logical"] == dry["fuel"] == 0 and dry["physical"] == report["before"]["dry"]["physical"]
            assert not grid.try_ignite_cell(points["dry"])
        elif report["stage"] == "deferred_removal" and now - start >= 10:
            report["stage"] = "post_removal"
            after = report["after"] = {k: sample(k) for k in points}
            for name in ("dry", "neighbor"):
                assert after[name]["burnt"] and after[name]["physical"] == after[name]["logical"] == 0
            assert after["normal"]["physical"] == report["before"]["normal"]["physical"]
            assert after["normal"]["burnt"] and not grid.try_ignite_cell(points["normal"])
            report["stage"] = "cut"
            pawn.set_actor_location(points["strip"] + u.Vector(0, 0, 110), False, True)
            report["cut"] = pawn.capture_grass_cut()
            report["repeat"] = pawn.capture_grass_cut()
            assert report["cut"] > 0 and report["repeat"] == 0
            start = now
        elif report["stage"] == "cut" and now - start > 5:
            report["strip_after"] = sample("strip")
            assert report["strip_after"]["physical"] < report["before"]["strip"]["physical"]
            assert report["strip_after"]["stumps"] == 0
            report["stage"] = "gpu_readback"
            values = report["texels"] = read_state(probe, world, tex, points)
            assert abs(values["normal"] - 128 / 255) < 0.01, values
            assert values["dry"] > 0.99 and values["neighbor"] > 0.99 and values["strip"] < 0.01, values
            report["stage"] = "complete"
            return finish()
        return True
    except Exception:
        return finish(traceback.format_exc())


try:
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    probe = build_probe()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.0)
except Exception:
    finish(traceback.format_exc())
