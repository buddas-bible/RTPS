"""Run inside the UE 5.8 Editor on its game thread."""
import json
import math
import time
import traceback
from pathlib import Path

import unreal as u


output = Path(__file__).resolve().parent
report = {"result": "FAIL", "stage": "material_graph", "graph": None, "cases": []}
maps = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)


def stage(name):
    report["stage"] = name
    (output / "editor-stage.txt").write_text(name, encoding="utf-8")


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def finish(passed, message=None):
    report.update(result="PASS" if passed else "FAIL", message=message)
    (output / "editor-result.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    if maps.is_in_play_in_editor():
        maps.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def load(name):
    asset = u.load_asset("/Game/Materials/" + name)
    require(asset is not None, f"Missing material or FX asset: {name}")
    return asset


def check_material():
    material = load("M_Grass3")
    library = u.MaterialEditingLibrary

    def inputs(name):
        node = u.find_object(material, "MaterialExpression" + name)
        require(node is not None, f"Missing Grass3 expression: {name}")
        return library.get_inputs_for_material_expression(material, node)

    direction_source = inputs("AppendVector_2")[0]
    rotation = direction_source
    if not isinstance(rotation, u.MaterialExpressionCustom):
        rotation = next(iter(inputs("Reroute_6")), None)
    require(isinstance(rotation, u.MaterialExpressionCustom), "Missing wind rotation in the UV branch")
    heading = next((node for node in library.get_inputs_for_material_expression(material, rotation)
                    if isinstance(node, u.MaterialExpressionCollectionParameter)
                    and str(node.get_editor_property("parameter_name")) == "WindDirection"), None)
    multiply = inputs("MaterialFunctionCall_9")[1]
    require(isinstance(multiply, u.MaterialExpressionMultiply), "Missing wind strength multiply")
    strength = library.get_inputs_for_material_expression(material, multiply)[1]
    for expression, name in ((heading, "WindDirection"), (strength, "WindStrength")):
        require(isinstance(expression, u.MaterialExpressionCollectionParameter), f"{name} is not a collection parameter")
        require(expression.get_editor_property("collection") == wind, f"{name} does not read MPC_Wind")
        require(str(expression.get_editor_property("parameter_name")) == name, f"Wrong MPC_Wind input for {name}")

    direction_link = rotation.get_name() + ".Heading"
    strength_link = multiply.get_name() + ".B -> MakeFloat2.Y"
    if direction_source != rotation:
        require(isinstance(direction_source, u.MaterialExpressionComponentMask) and
                library.get_inputs_for_material_expression(material, direction_source)[0] == heading,
                "The instance-space wind conversion does not use MPC_Wind direction")
        position = inputs("NamedRerouteDeclaration_22")[0]
        bend = library.get_inputs_for_material_expression(material, position)[1]
        require(isinstance(bend, u.MaterialExpressionCustom), "Missing directional blade deformation")
        bend_inputs = library.get_inputs_for_material_expression(material, bend)
        require(bend_inputs[0] ==
                u.find_object(material, "MaterialExpressionNamedRerouteDeclaration_18"),
                "The final blade position does not use instance-space wind")
        require(bend_inputs[1] == multiply, "Blade deformation does not use MPC_Wind strength")
        direction_link += " + " + bend.get_name() + ".WindIS"
        strength_link = multiply.get_name() + ".B -> " + bend.get_name() + ".Sway"

    return {
        "asset": material.get_path_name(),
        "collection": wind.get_path_name(),
        "links": {
            "WindDirection": direction_link,
            "WindStrength": strength_link,
        },
    }


def active_components(world, system):
    return [
        component for component in u.ObjectIterator(u.NiagaraComponent)
        if component.get_world() == world and component.get_asset() == system and component.is_active()
    ]


def particle_count(world, component):
    cache = u.NiagaraSimCacheFunctionLibrary.create_niagara_sim_cache(world)
    u.NiagaraSimCacheFunctionLibrary.capture_niagara_sim_cache_immediate(
        cache, u.NiagaraSimCacheCreateParameters(), component, True, 0.01666
    )
    if not cache.is_cache_valid():
        return 0
    return len(cache.read_vector_attribute("Velocity", "SimpleSpriteBurst", 0))


def cut_mask(world, location):
    origin = u.MaterialLibrary.get_vector_parameter_value(world, cut_parameters, "CutMapOrigin")
    width = u.MaterialLibrary.get_scalar_parameter_value(world, cut_parameters, "CutMapSize")
    require(width > 0, "Cut map size is zero")
    return u.RenderingLibrary.read_render_target_raw_uv(
        world, target, (location.x - origin.r) / width, (location.y - origin.g) / width
    ).r


def invoke_cut(pawn):
    key = u.Key()
    key.import_text('(KeyName="F")')
    # K2 can renumber the generated input event when the Blueprint compiles.
    for suffix in range(32):
        name = f"InpActEvt_F_K2Node_InputKeyEvent_{suffix}"
        try:
            pawn.call_method(name, (key,))
            return
        except Exception as error:
            if "Failed to find function" not in str(error):
                raise
    raise RuntimeError("F cut event was not found on the possessed Blueprint")


cases = (("yaw90", 1.0), ("strength_zero", 0.0))
case_index = 0
phase = "begin"
settle_until = None
observation = None
deadline = time.monotonic() + 90.0


def tick(_):
    global case_index, phase, settle_until, observation, deadline
    try:
        require(time.monotonic() < deadline, "Timed out waiting for the current verification step")
        world = editor.get_game_world()
        if not world:
            return True
        controller = u.GameplayStatics.get_player_controller(world, 0)
        pawn = controller.get_controlled_pawn() if controller else None
        if not pawn or pawn.get_class() != character_class or not pawn.is_locally_controlled():
            return True
        if settle_until is None:
            settle_until = time.monotonic() + 3.0
            return True
        if time.monotonic() < settle_until:
            return True

        name, strength = cases[case_index]
        heading = u.LinearColor(-math.sqrt(0.5), math.sqrt(0.5), 0, 0)
        if phase == "begin":
            observation = {"case": name, "pass": False}
            report["cases"].append(observation)
            stage(f"{name}/wind_sync")
            deadline = time.monotonic() + 20.0
            u.MaterialLibrary.set_vector_parameter_value(world, wind, "WindDirection", heading)
            u.MaterialLibrary.set_scalar_parameter_value(world, wind, "WindStrength", strength)
            u.get_default_object(u.RenderingLibrary).call_method(
                "ClearRenderTarget2D", (world, target, u.LinearColor(0, 0, 0, 1))
            )
            phase = "cut"
            return True

        if phase == "cut":
            collection = u.NiagaraFunctionLibrary.get_niagara_parameter_collection(world, niagara_wind)
            value = collection.get_color_parameter("WindDirection")
            actual_strength = collection.get_float_parameter("WindStrength")
            if max(abs(value.r - heading.r), abs(value.g - heading.g), abs(actual_strength - strength)) > 1e-5:
                return True

            stage(f"{name}/cut")
            observation["wind"] = [value.r, value.g, actual_strength]
            location = pawn.get_actor_location()
            grass = 0
            for mesh in u.ObjectIterator(u.InstancedStaticMeshComponent):
                if mesh.get_world() != world:
                    continue
                source = mesh.get_material(0)
                while isinstance(source, u.MaterialInstanceDynamic):
                    source = source.get_editor_property("parent")
                if source == material:
                    grass += len(mesh.get_instances_overlapping_sphere(location, 250.0, True))
            observation["grass_instances"] = grass
            require(grass > 0, "No nearby M_Grass3 instances")
            observation["mask_before"] = cut_mask(world, location)
            old_bursts = {component.get_path_name() for component in active_components(world, burst)}
            invoke_cut(pawn)
            observation["mask_after"] = cut_mask(world, location)
            require(observation["mask_before"] == 0 and observation["mask_after"] == 255, "F did not update the cut mask")
            pending[:] = [location, old_bursts]
            stage(f"{name}/particles")
            deadline = time.monotonic() + 20.0
            phase = "particles"
            return True

        location, old_bursts = pending
        new_bursts = [component for component in active_components(world, burst) if component.get_path_name() not in old_bursts]
        if not new_bursts:
            return True
        distances = [u.MathLibrary.vector_distance(component.get_world_location(), location) for component in new_bursts]
        observation["burst_distances_cm"] = distances
        require(len(distances) == 1 and distances[0] < 0.01, "Expected one burst at the cut position")
        ambient_count = sum(particle_count(world, component) for component in active_components(world, ambient))
        burst_count = particle_count(world, new_bursts[0])
        observation["particle_counts"] = {"NS_GrassCut": burst_count, "NS_GrassCutAmbient": ambient_count}
        if not burst_count or not ambient_count:
            return True
        observation["pass"] = True
        case_index += 1
        if case_index == len(cases):
            stage("complete")
            return finish(True)
        phase = "begin"
        return True
    except Exception:
        return finish(False, traceback.format_exc())


try:
    stage("material_graph")
    wind = load("MPC_Wind")
    material = load("M_Grass3")
    report["graph"] = check_material()
    stage("level_load")
    require(maps.load_level("/Game/ThirdPerson/Maps/BezierGrassTest"), "Could not load BezierGrassTest")
    character_class = u.load_class(None, "/Game/BP_RTPSCharacterPlayer.BP_RTPSCharacterPlayer_C")
    require(character_class is not None, "Missing player Blueprint")
    cut_parameters = load("MPC_GrassInteraction")
    target = load("RT_GrassCut")
    niagara_wind = load("NPC_Wind")
    burst = load("NS_GrassCut")
    ambient = load("NS_GrassCutAmbient")
    pending = []
    stage("pie_startup")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    maps.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, 0.15)
except Exception:
    finish(False, traceback.format_exc())
