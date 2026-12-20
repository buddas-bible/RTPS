"""B02. Run via UnrealEditor-Cmd -ExecutePythonScript. No viewport capture or hardware input."""
import json
import math
import time
import traceback
from pathlib import Path

import unreal as u

out = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "BossTests" / "B02.json"
out.parent.mkdir(exist_ok=True, parents=True)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
game, ml, rt = u.GameplayStatics, u.MaterialEditingLibrary, u.RenderingLibrary
report = dict(stage="B02", screenshots=False, result="RUNNING", step="material", rolls=[], contacts={})
deadline = time.monotonic() + 300
get = lambda obj, k: obj.get_editor_property(k)


def stage(label):
    report["step"] = label
    out.write_text(json.dumps(report, indent=2), encoding="utf-8")


def require(test, detail):
    if not test:
        raise AssertionError(detail)


def shader_probe(grass):
    # Compile the live WPO bend expression into an unsaved, unlit numerical probe.
    # Offset is zero because the world-space test vertex is already on the rest curve.
    def sources(node):
        return {str(get(pin, "input_name")): source for pin, source in
                zip(get(node, "inputs"), ml.get_inputs_for_material_expression(grass, node))}

    guard = ml.get_material_property_input_node(grass, u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    final = sources(guard)
    bend = final["Offset"]
    links = sources(bend)
    require(links["RootWS"] == final["RootWS"] and links["VertexWS"] == final["VertexWS"], "world coordinates")
    require(links["BladeT"] == sources(links["Offset"])["BladeT"], "wind/length input")
    require(str(get(links["Field"], "parameter_name")) == "MeadowBend", "field input")
    require(str(get(links["InvExtent"], "parameter_name")) == "MeadowInverseExtent", "scale input")
    report["wpo"] = [guard.get_name(), bend.get_name(), links["Offset"].get_name()]
    mat = u.new_object(u.Material)
    mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)

    def node(cls, **values):
        n = ml.create_material_expression(mat, cls)
        n.set_editor_properties(values)
        return n

    def link(a, b, k):
        require(ml.connect_material_expressions(a, "", b, k), k)

    pins = []
    for key in links:
        pin = u.CustomInput()
        pin.set_editor_property("input_name", key)
        pins.append(pin)
    delta = node(u.MaterialExpressionCustom, code=get(bend, "code"), inputs=pins,
                 output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    for key in ("RootWS", "VertexWS"):
        link(node(u.MaterialExpressionVectorParameter, parameter_name=key), delta, key)
    for key in ("InvExtent", "BladeT"):
        link(node(u.MaterialExpressionScalarParameter, parameter_name=key), delta, key)
    link(node(u.MaterialExpressionConstant3Vector), delta, "Offset")
    link(node(u.MaterialExpressionTextureObjectParameter, parameter_name="Field",
              texture=get(links["Field"], "texture")), delta, "Field")
    # Encode signed centimetres for an emissive output.
    scale = node(u.MaterialExpressionMultiply, const_b=1.0 / 100.0)
    bias = node(u.MaterialExpressionAdd, const_b=0.5)
    link(delta, scale, "A")
    link(scale, bias, "A")
    require(ml.connect_material_property(bias, "", u.MaterialProperty.MP_EMISSIVE_COLOR), "probe output")
    ml.recompile_material(mat)
    return mat


def unit(v):
    n = max(1e-6, math.hypot(v.x, v.y))
    return [v.x/n, v.y/n]


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def pos(v):
    return [round(a, 3) for a in (v.x, v.y, v.z)]


def nearest_blade(world, point):
    best = 150.0
    chosen = None
    for comp in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if comp.get_world() != world or not comp.get_instance_count():
            continue
        mesh = get(comp, "static_mesh")
        if not mesh or mesh.get_name() != "SM_Grass":
            continue
        for idx in comp.get_instances_overlapping_sphere(point, 85.0, True):
            tr = comp.get_instance_transform(idx, True)
            diff = tr.translation - point
            dist = math.hypot(diff.x, diff.y)
            if dist < best:
                best, chosen = dist, (comp, idx, tr)
    require(chosen and best < 18, ("nearest grass", best))
    return chosen


def rest_tip(comp, idx, tr):
    # The same per-instance rest length convention used by FGrassShape::GetRestCurve.
    material = comp.get_material(0)
    param = material.get_scalar_parameter_value
    stride = get(comp, "num_custom_data_floats")
    data = get(comp, "per_instance_sm_custom_data")

    def lerp(name, slot):
        alpha = data[idx*stride+slot] if slot < stride else 0
        return param(name + " Min") * (1-alpha) + param(name + " Max") * alpha

    mx, mz = lerp("Mid Point", 0), lerp("Curve", 1)
    height = param("Grass Height")
    length = (2*height + math.hypot(mx, mz) + math.hypot(height-mx, mz)) / 3
    tip = tr.transform_location(u.Vector(height * 100 * abs(tr.scale3d.x) / length, 0, 0))
    require(tip.z > tr.translation.z, ("blade height", pos(tip), pos(tr.translation)))
    return tip


def test(world, hero, knight, pc):
    now = lambda: game.get_time_seconds(world)
    location = hero.get_actor_location
    field_component = get(hero, "grass_bend")
    field = get(field_component, "field")
    recovery = get(field_component, "recovery_seconds")
    grid = next(o for o in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if o.get_outer() == world)
    inputs = next(o for o in u.ObjectIterator(u.EnhancedInputLocalPlayerSubsystem) if o.get_world() == world)
    camera = game.get_player_camera_manager(world, 0)
    mesh = hero.get_component_by_class(u.SkeletalMeshComponent)
    report.update(map=game.get_current_level_name(world), recovery_seconds=recovery,
                  standalone=u.SystemLibrary.is_standalone(world), input="Enhanced Input action injection")
    require(report["map"] == "L_BossMeadow", report["map"])
    require(isinstance(hero, u.RTPSHero) and isinstance(pc, u.RTPSBossPlayerController), "controller classes")
    stage("input")
    context = u.load_asset("/Game/BossEncounter/Input/IMC_BossGameplay")
    actions = {}
    mapping = {}
    for row in context.default_key_mappings.mappings:
        action = row.action.get_name().replace("IA_Boss","").replace("IA_","")
        actions[action] = row.action
        mapping[row.key.export_text()] = [action, len(row.modifiers)]
    report["mapping"] = mapping
    for key in ("W", "A", "S", "D", "Mouse2D", "LeftShift", "LeftControl", "Q", "SpaceBar"):
        require(key in mapping, key)
    require(not {"F4", "F6", "F7"}.intersection(mapping), "legacy shortcuts")
    report["legacy_bindings"] = [k for k in mapping if k in {"F4", "F6", "F7"}]
    require(mapping["S"] == ["Move", 2], "swizzle and negate")
    require(get(hero, "rolling") is False, "initial pose")
    require(field, "missing pressure field")
    report["initial_input_priority"] = inputs.has_mapping_context(context)
    require(report["initial_input_priority"] is not None, "no mapping on spawn")
    hero.refresh_gameplay_input()
    hero.refresh_gameplay_input()

    def action(name, x=1, y=0):
        inputs.inject_input_vector_for_action(actions[name], u.Vector(x, y, 0), [], [])

    def wait(seconds):
        until = now() + seconds
        while now() < until:
            yield

    def tap(name):
        action(name)
        yield from wait(.16)

    def move(seconds, axis=(0, 1), sprint=False):
        until = now() + seconds
        while now() < until:
            action("Move", *axis)
            if sprint:
                action("Sprint")
            yield

    def reset(x=550, y=50, yaw=180):
        hero.get_component_by_class(u.CharacterMovementComponent).stop_movement_immediately()
        hero.set_actor_location(u.Vector(x, y, 205), False, True)
        pc.set_control_rotation(u.Rotator(pitch=-7, yaw=yaw, roll=0))
        yield from wait(.33)

    wind = u.load_asset("/Game/Materials/MPC_Wind")
    u.MaterialLibrary.set_scalar_parameter_value(world, wind, "WindStrength", 0.0)
    yield from wait(recovery + .35)
    report["wind_strength"] = u.MaterialLibrary.get_scalar_parameter_value(world, wind, "WindStrength")
    require(report["wind_strength"] == 0 and inputs.has_mapping_context(context) is not None, "wind or input")
    stage("camera_relative")
    start_yaw = pc.get_control_rotation().yaw
    # RTPS enables legacy controller scales. Inject a quarter turn in action units.
    action("Look", 90 / pc.get_deprecated_input_yaw_scale(), 0)
    yield from wait(.25)
    yaw = pc.get_control_rotation().yaw
    begin = location()
    yield from move(.55)
    walk_speed = hero.get_velocity().length()
    delta = location() - begin
    report["free"] = dict(start_yaw=start_yaw, end_yaw=yaw, travel=pos(delta), walk_speed=walk_speed)
    require(abs((yaw - start_yaw) % 360 - 90) < 2 and delta.y < -80 and abs(delta.x) < 5, report["free"])
    yield from move(.55, sprint=True)
    speed = hero.get_velocity().length()
    report["free"]["sprint_speed"] = speed
    require(speed > walk_speed * 1.5, speed)
    yield from wait(.3)
    stage("lock")
    yield from tap("LockOn")
    yield from wait(.4)
    locked = lambda: get(pc, "lock_target") == knight
    require(locked(), "lock failed")
    start = location()
    yield from move(.7, (1, 0))
    target = knight.get_actor_location()
    toward = unit(target - location())
    lock = dict(strafe=pos(location()-start), facing=dot(toward,unit(hero.get_actor_forward_vector())),
                camera=dot(toward,unit(u.MathLibrary.get_forward_vector(camera.get_camera_rotation()))),
                radius_delta=abs((target-start).length()-(target-location()).length()))
    report["lock"] = lock
    require(lock["facing"] > .98 and lock["camera"] > .97 and lock["radius_delta"] < 50 and
            (location()-start).length() > 100, lock)
    yield from wait(.25)
    begin = location()
    right = unit(u.MathLibrary.get_right_vector(pc.get_control_rotation()))
    action("Roll")
    yield from move(.12, (1, 0))
    yield from wait(.8)
    lock["roll_dot"] = dot(unit(location() - begin), right)
    lock["facing_after_roll"] = dot(unit(target - location()), unit(hero.get_actor_forward_vector()))
    require(locked() and lock["roll_dot"] > .98 and lock["facing_after_roll"] > .98, lock)
    yield from tap("LockOn")
    require(not locked(), "unlock failed")
    yield from tap("LockOn")
    require(locked(), "relock failed")
    yield from reset(2000, 50)
    require(not locked(), "range release")
    report["lock"]["range_release"] = True


    stage("camera_collision")
    yield from reset()
    # Use the knight capsule as a temporary camera-channel obstacle in this PIE world.
    capsule = knight.get_component_by_class(u.CapsuleComponent)
    old_response = capsule.get_collision_response_to_channel(u.CollisionChannel.ECC_CAMERA)
    original = knight.get_actor_location()
    def arm():
        return (camera.get_camera_location() - location()).length()
    far = arm()
    capsule.set_collision_response_to_channel(u.CollisionChannel.ECC_CAMERA, u.CollisionResponseType.ECR_BLOCK)
    knight.set_actor_location(location() + u.Vector(210, -30, 70), False, True)
    yield from wait(.25)
    short = arm()
    knight.set_actor_location(original, False, True)
    capsule.set_collision_response_to_channel(u.CollisionChannel.ECC_CAMERA, old_response)
    yield from wait(.25)
    report["camera_arm_cm"] = [far, short, arm()]
    require(short < far * .8 and abs(arm() - far) < 10, report["camera_arm_cm"])

    for angle in range(0, 360, 45):
        stage("roll_" + str(angle))
        yield from reset(yaw=0)
        begin = location()
        theta = math.radians(angle)
        direction = [math.cos(theta), math.sin(theta)]
        # Hold the button past the end of the roll to catch unintended repeat activation.
        started = now()
        active = False
        count = 0
        head_min = 999
        while now() - started < 1.02:
            if now() - started < .15:
                action("Move", direction[1], direction[0])
            action("Roll")
            yield
            rolling = get(hero, "rolling")
            if rolling:
                if not active:
                    count += 1
                head_min = min(head_min, mesh.get_socket_location("head").z - location().z)
            active = rolling
        travel = location() - begin
        sample = dict(angle=angle, count=count, distance_cm=math.hypot(travel.x, travel.y),
                      dot=dot(unit(travel), direction), head_min_cm=head_min, travel=pos(travel))
        report["rolls"].append(sample)
        require(not active and count == 1 and 380 < sample["distance_cm"] < 460 and
                sample["dot"] > .985 and head_min < -35 and mesh.get_anim_instance(), sample)
        yield from wait(.1)

    stage("grass_setup")
    yield from reset()
    yield from wait(recovery + .3)
    comp, idx, tr = nearest_blade(world, u.Vector(350, 50, 100))
    root = tr.translation
    tip = rest_tip(comp, idx, tr)
    material = comp.get_material(0)
    require(material.get_texture_parameter_value("MeadowBend") == field, "live grass material binding")
    inv = material.get_scalar_parameter_value("MeadowInverseExtent")
    require(inv > 0, "world scale")
    report["blade"] = dict(index=idx, root=pos(root), rest_tip=pos(tip), inv_extent=inv)
    cut = u.load_asset("/Game/Materials/RT_GrassCut")
    interaction = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    probe_mid = u.MaterialLibrary.create_dynamic_material_instance(world, probe)
    probe_mid.set_texture_parameter_value("Field", field)
    probe_mid.set_scalar_parameter_value("InvExtent", inv)
    probe_mid.set_vector_parameter_value("RootWS", u.LinearColor(root.x, root.y, root.z, 1))
    pixel = rt.create_render_target2d(world, 1, 1, u.TextureRenderTargetFormat.RTF_RGBA16F)

    def displacement(t):
        point = tip if t else root
        probe_mid.set_vector_parameter_value("VertexWS", u.LinearColor(point.x, point.y, point.z, 1))
        probe_mid.set_scalar_parameter_value("BladeT", t)
        rt.draw_material_to_render_target(world, pixel, probe_mid)
        color = rt.read_render_target_raw_pixel(world, pixel, 0, 0)
        return [round((v - .5) * 100, 4) for v in (color.r, color.g, color.b)]

    def pressure(p):
        rgb = rt.read_render_target_raw_uv(world, field, p.x * inv + .5, p.y * inv + .5)
        # ReadRenderTargetRawUV reports bytes for RGBA8. The material samples normalized channels.
        return [round((2 * rgb.r - rgb.b)/255, 4), round((2 * rgb.g - rgb.b)/255, 4)]

    def measure():
        origin = u.MaterialLibrary.get_vector_parameter_value(world, interaction, "CutMapOrigin")
        width = u.MaterialLibrary.get_scalar_parameter_value(world, interaction, "CutMapSize")
        require(width > 0, "cut extent")
        uv = [(root.x - origin.r)/width, (root.y - origin.g)/width]
        require(all(0 <= v <= 1 for v in uv), ("CutMap UV", uv))
        cell = grid.get_cell_at_location(root)
        return dict(field=pressure(root), root_delta=displacement(0), tip_delta=displacement(1),
                    state=dict(roots=cell.instance_count, fuel=cell.fuel, stumps=cell.stump_count,
                               total=comp.get_instance_count(), root=pos(comp.get_instance_transform(idx, True).translation),
                               cut=rt.read_render_target_raw_uv(world, cut, *uv).r))

    for kind in ("walk", "sprint", "roll", "cross"):
        stage("bend_" + kind)
        cross = kind == "cross"
        direction = [0, 1] if cross else [-1, 0]
        yield from reset(350, -150, 90) if cross else reset()
        yield from wait(recovery + .3)
        initial = measure()
        samples = dict(before=initial)
        report["contacts"][kind] = samples
        start = now()
        while dot(pos(location() - root), direction) < 14 and now() - start < 1.8:
            if kind == "roll":
                action("Roll")
            if kind == "sprint":
                action("Sprint")
            action("Move", 0, 1)
            yield
        after = measure()
        samples["contact"] = after
        samples["direction"] = direction
        require(dot(after["field"], direction) > .12, after)
        tip_delta = after["tip_delta"]
        require(dot(tip_delta, direction) > 1 and tip_delta[2] < -1, after)
        require(abs(tip_delta[0] * direction[1] - tip_delta[1] * direction[0]) < 1, after)
        while get(hero, "rolling") or hero.get_velocity().length() > 1:
            require(now() - start < 3, "movement did not stop")
            yield
        stopped = now()
        yield from wait(.5 * recovery)
        samples["halfway"] = measure()
        while now() < stopped + recovery + .02:
            yield
        samples["seconds_after_stop"] = now() - stopped
        restored = measure()
        samples["recovered"] = restored
        peak = math.dist(after["tip_delta"], initial["tip_delta"])
        ratio = math.dist(restored["tip_delta"], initial["tip_delta"]) / peak
        samples.update(peak_cm=peak, residual_fraction=ratio)
        require(math.dist(samples["halfway"]["tip_delta"], initial["tip_delta"]) < peak, "no decay")
        require(max(map(abs, initial["field"] + restored["field"])) < .01 and ratio <= .05, samples)
        for reading in (initial, after, samples["halfway"], restored):
            require(max(map(abs, reading["root_delta"])) < .1 and reading["state"] == initial["state"], reading)
    contacts = report["contacts"]
    require(contacts["roll"]["peak_cm"] > contacts["sprint"]["peak_cm"] > contacts["walk"]["peak_cm"], "force order")
    rt.release_render_target2d(pixel)
    stage("jump_landing")
    yield from reset()
    yield from wait(recovery + .2)
    action("Jump")
    yield from wait(.35)
    height = location().z
    require(height > 250, ("jump", height))
    start = now()
    while not hero.get_component_by_class(u.CharacterMovementComponent).is_moving_on_ground():
        require(now() - start < 2, "landing timeout")
        yield
    yield from wait(.08)
    radial = [pressure(location() + u.Vector(x, y, 0)) for x, y in ((55, 0), (-55, 0), (0, 55), (0, -55))]
    report["landing"] = dict(height=height, radial=radial)
    require(min(radial[0][0], -radial[1][0], radial[2][1], -radial[3][1]) > .2, radial)
    stage("lost_target")
    yield from tap("LockOn")
    require(locked(), "lock before removal")
    knight.destroy_actor()
    yield from wait(.3)
    require(not get(pc, "lock_target"), "stale lock")
    report["lock"]["target_removed"] = True


def finish(error=None):
    report.update(result="FAIL" if error else "PASS", failedStep=report["step"] if error else None, error=error)
    stage(report["step"] if error else "complete")
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def tick(_):
    global runner
    try:
        require(time.monotonic() < deadline, "timeout")
        if runner is None:
            world = editor.get_game_world()
            state = game.get_game_state(world) if world else None
            if not isinstance(state, u.RTPSBossGameState) or not get(state, "encounter_ready"):
                return True
            runner = test(world, game.get_player_pawn(world, 0), get(state, "ash_knight"),
                          game.get_player_controller(world, 0))
        next(runner)
        return True
    except StopIteration:
        runner = None
        return finish()
    except Exception:
        runner = None
        return finish(traceback.format_exc())


try:
    runner = None
    stage("material")
    grass = u.load_asset("/Game/Materials/M_Grass3")
    probe = shader_probe(grass)
    stage("ready")
    require(levels.load_level("/Game/BossEncounter/Maps/L_BossMeadow"), "map")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, 0.0)
except Exception:
    finish(traceback.format_exc())
