"""Run with ExecutePythonScript, RTPS_GRASS_MOISTURE_TEST_DIR and RTPSGrassCutJson."""

import json
import math
import os
import time
import traceback
from pathlib import Path

import unreal as u


folder = Path(os.environ["RTPS_GRASS_MOISTURE_TEST_DIR"])
output = folder / "S07-result.json"
cuts = folder / "cuts.jsonl"
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
materials = u.MaterialEditingLibrary
state = {"result": "RUNNING", "stage": "material_graph", "cases": []}
deadline = time.monotonic() + 150
phase = "setup"
ready_at = None
pressed_at = None
effect_paths = set()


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


def rgb(value):
    return [value.r, value.g, value.b]


def make_tint_probe():
    def named(name):
        return u.find_object(grass, "MaterialExpression" + name)

    def inputs(node):
        return list(materials.get_inputs_for_material_expression(grass, node))

    # Follow the actual base color and subsurface tint branches on M_Grass3.
    branches = [inputs(named(f"NamedRerouteDeclaration_{index}"))[0] for index in (16, 13)]
    # S10 blends the original moisture-tinted color (A) with the burnt color (B).
    branches = [inputs(node)[0] if isinstance(node, u.MaterialExpressionLinearInterpolate)
                else node for node in branches]
    assert all(isinstance(node, u.MaterialExpressionMultiply) for node in branches)
    tint = inputs(branches[0])[1]
    assert tint == inputs(branches[1])[1] and isinstance(tint, u.MaterialExpressionCustom)
    # An authored cell selects its type palette. S07 probes the unpainted fallback.
    if tint.get_editor_property("description") == "Grass type | moisture fallback, normal, dry":
        fallback, cell_type, normal, dry, moisture = inputs(tint)
        assert isinstance(cell_type, u.MaterialExpressionVertexInterpolator)
        assert [str(n.get_editor_property("parameter_name")) for n in (normal, dry, moisture)] == [
            "Meadow Normal Tint", "Meadow Dry Tint", "Moisture"]
        tint = fallback
    bindings = inputs(tint)
    assert [str(node.get_editor_property("parameter_name")) for node in bindings] == ["Moisture", "DryTint"]
    assert all(node.get_editor_property("collection") == collection for node in bindings)
    state["material_graph"] = {"material": grass.get_path_name(), "tint": tint.get_name(),
                               "branches": [node.get_name() for node in branches]}

    # Compile the same tint shader and bindings into a one-texel diagnostic target.
    probe = u.new_object(u.Material, name="GrassMoistureProbe")
    probe.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
    custom = materials.create_material_expression(probe, u.MaterialExpressionCustom, 0, 0)
    custom.set_editor_properties(dict(code=tint.get_editor_property("code"),
                                      output_type=tint.get_editor_property("output_type"),
                                      inputs=tint.get_editor_property("inputs")))
    for source in bindings:
        parameter = materials.create_material_expression(probe, u.MaterialExpressionCollectionParameter, -300, 0)
        name = source.get_editor_property("parameter_name")
        parameter.set_editor_properties(dict(collection=collection, parameter_name=name))
        assert materials.connect_material_expressions(parameter, "", custom, str(name))
    # Canvas readback can clip values above 1, so encode the tint in a smaller range.
    encode = materials.create_material_expression(probe, u.MaterialExpressionMultiply, 250, 0)
    encode.set_editor_property("const_b", 0.25)
    assert materials.connect_material_expressions(custom, "", encode, "A")
    assert materials.connect_material_property(encode, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    materials.recompile_material(probe)
    return probe


def snapshot(component):
    lib = u.NiagaraSimCacheFunctionLibrary
    cache = lib.create_niagara_sim_cache(component)
    return lib.capture_niagara_sim_cache_immediate(cache, u.NiagaraSimCacheCreateParameters(), component)


def read_palette(world, pieces, rows):
    components = {c.get_path_name(): c for c in u.ObjectIterator(u.InstancedStaticMeshComponent)
                  if c.get_world() == world}
    palette = {}
    error = 0.0
    for piece, base, tip in zip(pieces, *rows):
        material = components[piece["component"]].get_material(0)
        # FireState binds a runtime texture on top of the authored palette.
        while isinstance(material, u.MaterialInstanceDynamic):
            material = material.get_editor_property("parent")
        if material not in palette:
            read = (materials.get_material_instance_vector_parameter_value if isinstance(material, u.MaterialInstanceConstant)
                    else materials.get_material_default_vector_parameter_value)
            palette[material] = [rgb(read(material, key)) for key in ("Grass Color2", "Grass Color3")]
        for color, reference in zip((rgb(base), [tip.x, tip.y, tip.z]), palette[material]):
            error = max(error, math.dist(color, [a * b for a, b in zip(reference, case["expected_tint"])]))
    return error


def active_effects(world):
    return {c.get_path_name(): c for c in u.ObjectIterator(u.NiagaraComponent)
            if c.get_world() == world and c.get_asset() == effect_asset and c.is_active()}


def tick(_):
    global phase, ready_at, target, case, pressed_at, effect_paths, dry_effect
    try:
        assert time.monotonic() < deadline, "Timed out"
        world = editor.get_game_world()
        pc = u.GameplayStatics.get_player_controller(world, 0) if world else None
        pawn = pc.get_controlled_pawn() if pc else None
        if not pawn:
            return True
        now = u.GameplayStatics.get_time_seconds(world)
        if ready_at is None:
            ready_at = now
        if now - ready_at < 5:
            return True
        if phase == "setup":
            target = u.RenderingLibrary.create_render_target2d(world, 1, 1, u.TextureRenderTargetFormat.RTF_RGBA16F)
            set_condition(world, 0.0)
            phase = "dry_shader"
            write()
            return True
        if phase.endswith("_shader"):
            state["stage"] = phase
            u.RenderingLibrary.draw_material_to_render_target(world, target, probe)
            measured = [value * 4.0 for value in rgb(u.RenderingLibrary.read_render_target_raw_uv(world, target, 0.5, 0.5))]
            case["shader_tint"] = measured
            assert math.dist(measured, case["expected_tint"]) < 0.005, (measured, case["expected_tint"])
            if phase == "wet_shader":
                dry_cache = snapshot(dry_effect)
                assert dry_cache, "Dry fragments expired before the moisture update"
                survivor = dry_cache.read_vector4_attribute("DynamicMaterialParameter2", "SimpleSpriteBurst")
                assert survivor and all(abs(v.w) < 0.00001 for v in survivor), "Dry fragments changed after the wet update"
                dry_colors = dry_cache.read_color_attribute("Color", "SimpleSpriteBurst")
                assert dry_colors and rgb(dry_colors[0]) == state["cases"][0]["particle_base_rgb"]
                state["dry_particles_retained_moisture_after_wet_update"] = len(survivor)
                pawn.set_actor_location(pawn.get_actor_location() + u.Vector(85, 0, 0), False, True)
            effect_paths = set(active_effects(world))
            state["stage"] = phase.replace("_shader", "_cut")
            u.SystemLibrary.execute_console_command(world, "Input.+key F 1", pc)
            phase = phase.replace("_shader", "_sample")
            pressed_at = now
            write()
            return True

        u.SystemLibrary.execute_console_command(world, "Input.-key F", pc)
        candidates = [c for name, c in active_effects(world).items() if name not in effect_paths]
        observed_cuts = [row for line in cuts.read_text(encoding="utf-8").splitlines()
                         if (row := json.loads(line))["captured"] > 0] if cuts.exists() else []
        assert now - pressed_at < 8.0, "No Niagara particles from F cut"
        if not candidates or len(observed_cuts) < len(state["cases"]):
            return True
        assert len(candidates) == 1, "F generated multiple piece systems"
        cache = snapshot(candidates[0])
        if not cache:
            return True
        emitter = "SimpleSpriteBurst"
        data = cache.read_vector4_attribute("DynamicMaterialParameter2", emitter)
        if not data:
            return True
        state["stage"] = phase
        pieces = observed_cuts[-1]["instances"]
        base = cache.read_color_attribute("Color", emitter)
        tip = cache.read_vector4_attribute("DynamicMaterialParameter3", emitter)
        assert len(data) == len(base) == len(tip) == len(pieces)
        case["particles"] = len(data)
        case["particle_moisture_min"] = min(v.w for v in data)
        case["particle_moisture_max"] = max(v.w for v in data)
        assert all(abs(v.w - case["moisture"]) < 0.00001 for v in data), "Incorrect particle moisture"
        case["particle_base_rgb"] = rgb(base[0])
        case["particle_tip_rgb"] = [tip[0].x, tip[0].y, tip[0].z]
        case["max_particle_palette_error"] = read_palette(world, pieces, (base, tip))
        assert case["max_particle_palette_error"] < 0.00001, "Particle did not inherit source palette"
        if phase == "dry_sample":
            dry_effect = candidates[0]
            set_condition(world, 1.0)
            phase = "wet_shader"
            write()
            return True
        assert math.dist(state["cases"][0]["shader_tint"], case["shader_tint"]) > 0.1
        assert math.dist(state["cases"][0]["particle_base_rgb"], case["particle_base_rgb"]) > 0.01
        state["stage"] = "complete"
        return finish(True)
    except Exception:
        return finish(False, traceback.format_exc())


def set_condition(world, moisture):
    global case
    u.MaterialLibrary.set_scalar_parameter_value(world, collection, "Moisture", moisture)
    actual = u.MaterialLibrary.get_scalar_parameter_value(world, collection, "Moisture")
    assert actual == moisture
    dry = rgb(u.MaterialLibrary.get_vector_parameter_value(world, collection, "DryTint"))
    case = {"moisture": actual, "expected_tint": [value + (1.0 - value) * actual for value in dry]}
    state["cases"].append(case)


try:
    write()
    assert not cuts.exists(), "Use a fresh result directory"
    grass = u.load_asset("/Game/Materials/M_Grass3")
    collection = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    effect_asset = u.load_asset("/Game/Materials/NS_GrassCutPieces")
    assert grass and collection and effect_asset
    probe = make_tint_probe()
    state["stage"] = "load_level"
    write()
    assert levels.load_level("/Game/ThirdPerson/Maps/BezierGrassTest")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    ticker = u.register_ticker_callback(tick, 0.04)
except Exception:
    finish(False, traceback.format_exc())
