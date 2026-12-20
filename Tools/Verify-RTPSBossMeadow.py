"""Run with UE 5.8 -ExecutePythonScript, -NoSteam and rendering enabled. No screenshots."""
from pathlib import Path
import json
import math
import runpy
import time
import traceback
import unreal as u

destination = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "BossTests" / "B01-PIE.json"
destination.parent.mkdir(parents=True, exist_ok=True)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
game = u.GameplayStatics
report = dict(stage="B01", mode="PIE", screenshots=False, result="RUNNING", step="load")
deadline = time.monotonic() + 180


def finish(error=None):
    report.update(result="FAIL" if error else "PASS", error=error)
    destination.write_text(json.dumps(report, indent=2), encoding="utf8")
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def check(_):
    try:
        if time.monotonic() >= deadline:
            raise TimeoutError(report["step"])
        world = editor.get_game_world()
        if not world:
            return True
        report["step"] = "ready"
        state = game.get_game_state(world)
        if not isinstance(state, u.RTPSBossGameState) or not state.get_editor_property("encounter_ready"):
            return True

        report["step"] = "actors"
        heroes = game.get_all_actors_of_class(world, u.RTPSHero)
        knights = game.get_all_actors_of_class(world, u.RTPSAshKnight)
        report["actors"] = dict(heroes=len(heroes), knights=len(knights))
        assert len(heroes) == len(knights) == 1
        hero, knight = heroes[0], knights[0]
        report["map"] = game.get_current_level_name(world)
        assert report["map"] == "L_BossMeadow"
        assert isinstance(game.get_game_mode(world), u.RTPSBossGameMode)
        assert isinstance(game.get_player_controller(world, 0), u.RTPSBossPlayerController)
        assert game.get_player_pawn(world, 0) == hero
        assert state.get_editor_property("ash_knight") == knight
        report["knight_materials"] = [material.get_name() for material in
                                      knight.get_component_by_class(u.SkeletalMeshComponent).get_materials()]
        assert report["knight_materials"] == ["MI_AshKnight_01", "MI_AshKnight_02"]
        assert not any(a.get_class().get_name() == "BP_RTPSCharacterPlayer_C"
                       for a in game.get_all_actors_of_class(world, u.Character))
        assert not game.get_all_actors_of_class(world, u.TextRenderActor)

        report["step"] = "facing"
        delta = knight.get_actor_location() - hero.get_actor_location()
        distance = math.hypot(delta.x, delta.y)
        report["distance_cm"] = distance
        assert abs(distance - 1400) < 1
        dots = []
        for actor, sign in ((hero, 1), (knight, -1)):
            forward = actor.get_actor_forward_vector()
            dots.append(sign * (delta.x * forward.x + delta.y * forward.y) / distance)
        report["facing"] = dots
        assert min(dots) > 0.99
        report["step"] = "view"
        camera = game.get_player_camera_manager(world, 0)
        to_knight = knight.get_actor_location() - camera.get_camera_location()
        axis = u.MathLibrary.get_forward_vector(camera.get_camera_rotation())
        report["camera_dot"] = (axis.x * to_knight.x + axis.y * to_knight.y + axis.z * to_knight.z) / math.hypot(
            to_knight.x, to_knight.y, to_knight.z)
        assert report["camera_dot"] > 0.95
        report["step"] = "morning"
        lights = game.get_all_actors_of_class(world, u.DirectionalLight)
        sun, = [o for o in lights if o.actor_has_tag("MeadowSun")]
        moon, = [o for o in lights if o.actor_has_tag("MeadowMoon")]
        report["moon_intensity"] = moon.get_component_by_class(u.DirectionalLightComponent).get_editor_property("intensity")
        assert report["moon_intensity"] == 0
        light = sun.get_component_by_class(u.DirectionalLightComponent)
        assert light.get_editor_property("atmosphere_sun_light") and light.get_editor_property("use_temperature")
        report["sun"] = dict(pitch=light.get_world_rotation().pitch,
                             intensity=light.get_editor_property("intensity"),
                             kelvin=light.get_editor_property("temperature"))
        assert abs(report["sun"]["pitch"] + 15) < 0.1
        assert report["sun"]["kelvin"] == 4400 and report["sun"]["intensity"] > 0
        report["step"] = "grass"
        grid = next(o for o in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if o.get_outer() == world)
        report["cells"] = {}
        for kind, x, y in [("NORMAL", -350, 50), ("DRY", -350, 550), ("NONE", 50, -6750)]:
            hit = u.SystemLibrary.line_trace_single(world, u.Vector(x, y, 1500), u.Vector(x, y, -1000),
                u.TraceTypeQuery.ECC_VISIBILITY, False, [hero, knight], u.DrawDebugTrace.NONE, True)
            assert hit, kind
            point = hit.to_tuple()[5]
            cell = grid.get_cell_at_location(point)
            actual = grid.get_grass_map_sample(point).type
            report["cells"][kind] = dict(x=x, y=y, ground_z=point.z, roots=cell.instance_count,
                                         fuel=cell.fuel, actual=str(actual))
            assert actual == getattr(u.RTPSGrassType, kind)
            if kind == "NONE":
                assert cell.instance_count == 0 and cell.fuel == 0
            else:
                assert cell.instance_count > 0 and cell.fuel > 0
        report["step"] = "preview"
        preview = runpy.run_path(str(destination.parents[2] / "Tools" / "RTPSMeadowPreview.py"))["preview"]
        report["sunset"] = preview("sunset")
        report["night"] = preview("night")
        assert 0 < report["sunset"]["sun"] < report["sun"]["intensity"]
        assert report["night"]["sun"] == 0 and report["night"]["moon"] > 0
        assert report["night"]["sky"] < report["sunset"]["sky"]
        assert report["night"]["wind"] > report["sunset"]["wind"]
        report["step"] = "complete"
        return finish()
    except Exception:
        return finish(traceback.format_exc())


try:
    destination.write_text(json.dumps(report), encoding="utf8")
    assert levels.load_level("/Game/BossEncounter/Maps/L_BossMeadow")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(check, 0.25)
except Exception:
    finish(traceback.format_exc())
