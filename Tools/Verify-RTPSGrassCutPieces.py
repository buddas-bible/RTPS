"""Run in a verification editor with -ExecutePythonScript and -RTPSGrassCutJson.

RTPS_GRASS_PIECE_TEST_DIR must point to a fresh directory. Set the command-line
JSONL path to cuts.jsonl in that directory.
"""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_GRASS_PIECE_TEST_DIR"])
source = folder / "cuts.jsonl"
output = folder / "S05-result.json"
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
emitter = "SimpleSpriteBurst"
state = {"result": "RUNNING", "stage": "start_pie", "frames": []}
deadline = time.monotonic() + 180
pawn_ready = None
pressed = None
released = False
effect = None
initial_count = 0


def write():
    pending = output.with_suffix(".tmp")
    pending.write_text(json.dumps(state, indent=2), encoding="utf-8")
    # Antivirus and indexers can briefly hold the destination open on Windows.
    for attempt in range(6):
        try:
            pending.replace(output)
            return
        except PermissionError:
            if attempt == 5:
                raise
            time.sleep(0.025)


def finish(passed, why=None):
    state["result"] = "PASS" if passed else "FAIL"
    state["error"] = why
    write()
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def capture(component):
    options = u.NiagaraSimCacheCreateParameters()
    cache = u.NiagaraSimCacheFunctionLibrary.create_niagara_sim_cache(component)
    return u.NiagaraSimCacheFunctionLibrary.capture_niagara_sim_cache_immediate(cache, options, component)


def check_colors(world, pieces, base_colors, tip_colors):
    components = {component.get_path_name(): component
                  for component in u.ObjectIterator(u.InstancedStaticMeshComponent)
                  if component.get_world() == world}
    palette = {}
    max_error = 0.0
    # Since S07 each piece carries its own moisture. A dry meadow does not emit
    # the untinted palette that the original S05 reference field used.
    params = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    dry = u.MaterialLibrary.get_vector_parameter_value(world, params, "DryTint")
    moisture_values = [piece.get("moisture", 1.0) for piece in pieces]
    state["moisture_range"] = [min(moisture_values), max(moisture_values)]
    assert 0 <= min(moisture_values) <= max(moisture_values) <= 1, "invalid source moisture"
    assert len(base_colors) == len(tip_colors) == len(pieces), "missing particle colors"
    for piece, base, tip in zip(pieces, base_colors, tip_colors):
        material = components[piece["component"]].get_material(0)
        # FireState binds a runtime texture on top of the authored palette.
        while isinstance(material, u.MaterialInstanceDynamic):
            material = material.get_editor_property("parent")
        if material not in palette:
            read = (u.MaterialEditingLibrary.get_material_instance_vector_parameter_value
                    if isinstance(material, u.MaterialInstanceConstant)
                    else u.MaterialEditingLibrary.get_material_default_vector_parameter_value)
            palette[material] = [read(material, name) for name in ("Grass Color2", "Grass Color3")]
        moisture = piece.get("moisture", 1.0)
        tint = [channel + (1 - channel) * moisture for channel in (dry.r, dry.g, dry.b)]
        for actual, expected in zip(((base.r, base.g, base.b, base.a), (tip.x, tip.y, tip.z, tip.w)), palette[material]):
            reference = (expected.r * tint[0], expected.g * tint[1], expected.b * tint[2], expected.a)
            max_error = max(max_error, math.dist(actual, reference))
    state["max_palette_error_rgba"] = max_error
    assert max_error < 0.00001, "particle colors differ from the source grass palette"


def find_ground_contact(world, pawn, positions, collision_counts, velocities):
    up = u.Vector(0, 0, 100)
    for point, count, velocity in zip(positions, collision_counts, velocities):
        if count < 1:
            continue
        hit = u.SystemLibrary.line_trace_single(
            world, point + up, point - up, u.TraceTypeQuery.ECC_VISIBILITY,
            False, [pawn], u.DrawDebugTrace.NONE)
        if hit:
            # UE exposes the fields through the native BreakHitResult tuple.
            blocking, _, _, _, _, floor, _, normal, _, actor, *_ = hit.to_tuple()
            if blocking and normal.z >= 0.5:
                signed_gap = point.z - floor.z
                gap = abs(signed_gap)
                nearest = state.get("nearest_ground_sample")
                if nearest is None or gap < abs(nearest["signed_gap_cm"]):
                    state["nearest_ground_sample"] = {"signed_gap_cm": signed_gap, "surface_normal_z": normal.z}
                if gap <= 8:
                    return {"particle_position": [point.x, point.y, point.z],
                            "surface_position": [floor.x, floor.y, floor.z], "surface_normal_z": normal.z,
                            "gap_cm": gap, "vertical_speed_cm_s": velocity.z,
                            "surface_actor": actor.get_name() if actor else None}
    return None


def tick(_):
    global pawn_ready, pressed, released, effect, initial_count
    try:
        assert time.monotonic() < deadline, state["stage"]
        world = editor.get_game_world()
        pc = u.GameplayStatics.get_player_controller(world, 0) if world else None
        pawn = pc.get_controlled_pawn() if pc else None
        if not pawn:
            return True
        now = u.GameplayStatics.get_time_seconds(world)
        if pawn_ready is None:
            pawn_ready = now
        if now - pawn_ready < 5:
            return True
        if pressed is None:
            state["stage"] = "wait_for_spawn"
            direction = u.MaterialLibrary.get_vector_parameter_value(world, wind, "WindDirection")
            state["shared_wind"] = {
                "direction": [direction.r, direction.g, direction.b],
                "strength": u.MaterialLibrary.get_scalar_parameter_value(world, wind, "WindStrength"),
            }
            u.SystemLibrary.execute_console_command(world, "Input.+key F 1", pc)
            pressed = now
            write()
            return True
        if not released:
            u.SystemLibrary.execute_console_command(world, "Input.-key F", pc)
            released = True
        if effect is None:
            effect = next((component for component in u.ObjectIterator(u.NiagaraComponent)
                           if component.get_world() == world and component.get_asset() == asset), None)
            assert effect or now - pressed < 5.0, "F did not spawn NS_GrassCutPieces"
            if effect is None:
                return True
        if not u.SystemLibrary.is_valid(effect) or not effect.is_active():
            if initial_count == 0:
                assert now - pressed < 12.0, "system never produced live particles"
                return True
            state["stage"] = "verify_landing"
            # A delayed first sample can arrive after the short flight has already ended.
            assert "ground_contact" in state, "no Niagara collision on a ground surface observed"
            state["peak_collided_particles"] = max(frame["collided"] for frame in state["frames"])
            assert state["peak_collided_particles"] == initial_count, "at least one particle missed collision"
            state["stage"] = "verify_expiry"
            state["expired"] = True
            state["expired_seconds_after_f"] = now - pressed
            state["stage"] = "complete"
            return finish(True)

        cache = capture(effect)
        if not cache:
            return True
        positions = cache.read_position_attribute("Position", emitter)
        if not positions:
            return True
        counts = cache.read_int_attribute("Number Of Collisions", emitter)
        rest = cache.read_float_attribute("RestCounter", emitter)
        velocities = cache.read_vector_attribute("Velocity", emitter)
        if "ground_contact" not in state:
            contact = find_ground_contact(world, pawn, positions, counts, velocities)
            if contact:
                state["ground_contact"] = contact
                state["ground_contact"]["seconds_after_f"] = now - pressed
        state["frames"].append({
            "seconds_after_f": now - pressed,
            "world_delta_seconds": u.GameplayStatics.get_world_delta_seconds(world),
            "alive": len(positions),
            "collided": max(sum(v > 0 for v in counts), sum(v > 0 for v in rest)),
            "falling": sum(v.z < -1 for v in velocities),
        })
        if initial_count == 0:
            state["stage"] = "verify_shape"
            initial_count = len(positions)
            cut = json.loads(source.read_text(encoding="utf-8").splitlines()[0])
            state["captured_curves"] = cut["captured"]
            state["spawned_particles"] = initial_count
            assert initial_count == cut["captured"], "particle count differs from S04 upper curves"
            for index, attr in enumerate(("DynamicMaterialParameter", "DynamicMaterialParameter1",
                                          "DynamicMaterialParameter2", "DynamicMaterialParameter3")):
                values = cache.read_vector4_attribute(attr, emitter)
                state[attr] = {"count": len(values), "sample": [values[0].x, values[0].y, values[0].z, values[0].w]
                               if values else None}
                if index < 3:
                    assert len(values) == initial_count and any(v.x or v.y or v.z for v in values), attr
                if index < 2:
                    errors = []
                    for value, piece in zip(values, cut["instances"]):
                        points = piece["tip"]
                        expected = [end - start for start, end in zip(points[0], points[index + 1])]
                        errors.append(math.dist((value.x, value.y, value.z), expected))
                    state[attr]["max_curve_offset_error_cm"] = max(errors)
                    assert max(errors) < 0.001, f"{attr} does not match the S04 curve"
            state["stage"] = "verify_color"
            colors = cache.read_color_attribute("Color", emitter)
            check_colors(world, cut["instances"], colors,
                         cache.read_vector4_attribute("DynamicMaterialParameter3", emitter))
            state["base_color_sample_rgba"] = [colors[0].r, colors[0].g, colors[0].b, colors[0].a]
            state["stage"] = "verify_landing"
        if "ground_contact" in state and state["frames"][-1]["collided"] == initial_count:
            state["stage"] = "verify_expiry"
        write()
        return True
    except Exception:
        return finish(False, traceback.format_exc())


try:
    write()
    assert not source.exists(), "cuts.jsonl already exists, use a fresh verification directory"
    asset = u.load_asset("/Game/Materials/NS_GrassCutPieces")
    wind = u.load_asset("/Game/Materials/MPC_Wind")
    assert asset, "missing NS_GrassCutPieces"
    assert wind, "missing MPC_Wind"
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.04)
except Exception:
    finish(False, traceback.format_exc())
