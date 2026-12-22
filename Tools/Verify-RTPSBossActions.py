"""B05. Run with -ExecutePythonScript in a separate standalone PIE editor, without screenshots."""
from pathlib import Path
import json
import math
import runpy
import time
import traceback
import unreal as u

saved = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))
out = saved / "BossTests" / "B05.json"
out.parent.mkdir(parents=True, exist_ok=True)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
game = u.GameplayStatics
deadline = time.monotonic() + 450
report = dict(stage="B05", result="RUNNING", screenshots=False, step="load")
engine = None
runner = None


def stage(step):
    report["step"] = step
    out.write_text(json.dumps(report, indent=2), encoding="utf8")


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def get(obj, key):
    return obj.get_editor_property(key)


def hp(actor):
    return get(get(get(actor, "attributes"), "health"), "current_value")


def blade(actor):
    return get(actor, "blade")


def stats(actor):
    b = blade(actor)
    data = {k: get(b, k) for k in ("attack_id", "samples", "contacts", "damage_events",
                                   "grass_roots", "grass_pieces", "pose_error", "interrupted", "pressure_count")}
    data["tip"] = list(get(b, "last_tip").to_tuple())
    data["first_root"] = list(get(b, "first_root").to_tuple())
    return data


def cut_pixel(world, xyz):
    mpc = u.load_asset("/Game/Materials/MPC_GrassInteraction")
    origin = u.MaterialLibrary.get_vector_parameter_value(world, mpc, "CutMapOrigin")
    width = u.MaterialLibrary.get_scalar_parameter_value(world, mpc, "CutMapSize")
    check(width > 0, "invalid CutMap")
    return u.RenderingLibrary.read_render_target_raw_uv(
        world, u.load_asset("/Game/Materials/RT_GrassCut"), (xyz[0]-origin.r)/width, (xyz[1]-origin.g)/width).r


def ready():
    world = editor.get_game_world()
    state = game.get_game_state(world) if world else None
    if isinstance(state, u.RTPSBossGameState) and get(state, "encounter_ready"):
        return get(state, "attempt_id").export_text()
    return None


def label(value):
    return str(value).split(".")[-1].split(":")[0].replace("_", "").lower()


def play(scenario, previous):
    stage("ready_" + scenario)
    while not ready() or ready() == previous:
        yield
    world = editor.get_game_world()
    state = game.get_game_state(world)
    hero = game.get_player_pawn(world, 0)
    knight = get(state, "ash_knight")
    combat, enemy = [get(a, "combat") for a in (hero, knight)]
    sword, great = blade(hero), blade(knight)
    inputs = next(s for s in u.ObjectIterator(u.EnhancedInputLocalPlayerSubsystem) if s.get_world() == world)
    actions = {name: u.load_asset("/Game/BossEncounter/Input/IA_Boss" + name)
               for name in ("Attack", "Heavy", "Spin", "Guard", "Retry", "Roll", "Move")}
    data = report[scenario] = dict(attempt=ready())
    report["map"] = game.get_current_level_name(world)
    check(report["map"] == "L_BossMeadow" and u.SystemLibrary.is_standalone(world), "standalone meadow")
    check(hp(hero) == hp(knight) == 100 and not get(combat, "resolved_strikes"), "fresh encounter")

    def stamina():
        return get(get(get(hero, "attributes"), "stamina"), "current_value")

    def inject(name):
        v = u.Vector(0, 1, 0) if name == "Move" else u.Vector(1, 0, 0)
        inputs.inject_input_vector_for_action(actions[name], v, [], [])

    def now():
        return game.get_time_seconds(world)

    def wait(delay, hold=None):
        t = now()
        while now()-t < delay:
            if hold:
                inject(hold)
            yield

    def until(predicate, reason, limit=2):
        t = now()
        while not predicate():
            check(now()-t < limit, (reason, stats(hero), stats(knight), stamina()))
            yield

    def swing(move):
        before = get(sword, "attack_id")
        if move in ("heavy", "charged"):
            yield from wait(.82 if move == "charged" else .1, "Heavy")
            check(get(hero, "charging") and get(sword, "attack_id") == before, "swing before release")
        else:
            inject("Spin" if move == "spin" else "Attack")
        yield from until(lambda: get(sword, "attack_id") != before, "attack " + move, .4)
        check(label(get(sword, "strike")) == move and get(sword, "attacking"), str(get(sword, "strike")))

    def position(seconds):
        yield from until(lambda: get(sword, "last_position") >= seconds, "position")
        check(get(sword, "attacking"), "early blendout")

    def finish_swing():
        yield from until(lambda: not get(sword, "attacking"), "end")
        yield

    def pressure(point):
        rgb = u.RenderingLibrary.read_render_target_raw_uv(world, get(get(hero, "grass_bend"), "field"),
                                                          point.x/16384+.5, point.y/16384+.5)
        return [(2*rgb.r-rgb.b)/255, (2*rgb.g-rgb.b)/255]

    def measure_bend(q):
        comp, index, tr = helpers["nearest_blade"](world, q)
        root = tr.translation
        tip = helpers["rest_tip"](comp, index, tr)
        material = comp.get_material(0)
        field = get(get(hero, "grass_bend"), "field")
        check(material.get_texture_parameter_value("MeadowBend") == field, "material binding")
        mid = u.MaterialLibrary.create_dynamic_material_instance(world, probe)
        mid.set_texture_parameter_value("Field", field)
        mid.set_scalar_parameter_value("InvExtent", material.get_scalar_parameter_value("MeadowInverseExtent"))
        mid.set_vector_parameter_value("RootWS", u.LinearColor(root.x, root.y, root.z, 1))
        rt = u.RenderingLibrary
        pixel = rt.create_render_target2d(world, 1, 1, u.TextureRenderTargetFormat.RTF_RGBA16F)
        def delta(t, v):
            mid.set_vector_parameter_value("VertexWS", u.LinearColor(v.x, v.y, v.z, 1))
            mid.set_scalar_parameter_value("BladeT", t)
            rt.draw_material_to_render_target(world, pixel, mid)
            color = rt.read_render_target_raw_pixel(world, pixel, 0, 0)
            return [round((a-.5)*100, 4) for a in (color.r, color.g, color.b)]
        return dict(root=list(root.to_tuple()), cut=cut_pixel(world, root.to_tuple()),
                    root_cm=delta(0, root), tip_cm=delta(1, tip))

    def field_check(radial):
        yield from wait(.05)
        p = get(sword, "pressure_point")
        d = get(sword, "pressure_direction")
        key = "radial" if radial else "lateral"
        sample = data[key] = dict(center=list(p.to_tuple()), direction=list(d.to_tuple()),
                                  stamps=get(sword, "pressure_count"), near=[])
        check(sample["stamps"] == 1 if radial else sample["stamps"] > 1, sample)
        if not radial:
            check(get(sword, "grass_roots") > 0, stats(hero))
            sample["direct_cut"] = cut_pixel(world, get(sword, "first_root").to_tuple())
            check(sample["direct_cut"] > 0, sample)
        probes = []
        for side in (-1, 1):
            axis = u.Vector(0, side, 0) if radial else u.Vector(-d.y*side, d.x*side, 0)
            q = p + axis * (110 if radial else 54)
            value = pressure(q)
            expected = axis if radial else d
            projection = value[0]*expected.x + value[1]*expected.y
            cut = cut_pixel(world, q.to_tuple())
            entry = dict(point=list(q.to_tuple()), pressure=value, projection=projection, cut=cut)
            sample["near"].append(entry)
            if not cut and projection > .08:
                bend = entry["bend"] = measure_bend(q)
                tip = bend["tip_cm"]
                if not bend["cut"] and tip[0]*expected.x + tip[1]*expected.y > .5 and tip[2] < -.1:
                    check(math.hypot(*bend["root_cm"]) < .1, bend)
                    probes.append((q, entry))
        check(len(probes) >= (2 if radial else 1), sample)
        far = p + u.Vector(0, 500, 0)
        sample["far"] = pressure(far)
        sample["far_bend"] = measure_bend(far)
        check(math.hypot(*sample["far_bend"]["tip_cm"]) < .1, sample["far_bend"])
        check(not any(sample["far"]) and not cut_pixel(world, far.to_tuple()), sample)
        yield from wait(get(get(hero, "grass_bend"), "recovery_seconds")+.15)
        for q, entry in probes:
            entry["restored"] = pressure(q)
            entry["recovery"] = measure_bend(q)
            check(math.dist(entry["recovery"]["root"], entry["bend"]["root"]) < .1 and
                  math.hypot(*entry["recovery"]["tip_cm"]) < .1, entry)
            check(not any(entry["restored"]) and not cut_pixel(world, q.to_tuple()), entry)

    yield from wait(.5)
    if scenario == "offense":
        context = u.load_asset("/Game/BossEncounter/Input/IMC_BossGameplay")
        keys = data["keys"] = {r.action.get_name(): r.key.export_text() for r in context.default_key_mappings.mappings}
        check(all(keys["IA_Boss" + a] == k for a, k in (("Heavy","E"), ("Spin","X"), ("Guard","F"))), keys)
        stage("buffer_early_and_lateral_pressure")
        yield from swing("light")
        yield from position(.10)
        inject("Attack")
        yield from position(.32)
        inject("Guard")
        yield from position(.55)
        check(not combat.is_guarding() and not get(sword, "queued_light"), "cancel during active window")
        yield from finish_swing()
        data["early"] = stats(hero)
        check(get(sword, "attack_id") == 1 and not get(sword, "interrupted"), data["early"])
        yield from field_check(False)
        stage("buffer_late")
        yield from swing("light")
        yield from position(.70)
        inject("Attack")
        yield from finish_swing()
        data["late"] = stats(hero)
        check(get(sword, "attack_id") == 2, data["late"])
        stage("cancel_recovery")
        yield from swing("light")
        yield from position(.35)
        inject("Attack")
        yield from position(.47)
        check(get(sword, "queued_light"), "missing buffered action")
        yield from finish_swing()
        check(label(get(sword, "strike")) == "returncut", "chain")
        yield from swing("light")
        yield from position(.59)
        yield from wait(.1, "Guard")
        data["cancel"] = stats(hero)
        check(combat.is_guarding() and get(sword, "interrupted") and not get(sword, "queued_light"), data["cancel"])
        yield from wait(3)
        for move, cost in (("heavy",24), ("charged",36), ("spin",30)):
            stage(move)
            yield from swing(move)
            row = data[move] = dict(stamina=stamina())
            check(row["stamina"] == 100-cost, row)
            angles = []
            started = now()
            while get(sword, "attacking"):
                check(now()-started < 2, "stuck swing")
                if get(sword, "samples"):
                    relative = get(sword, "last_tip") - hero.get_actor_location()
                    angles.append(math.atan2(relative.y, relative.x))
                yield
            row.update(stats(hero))
            check(not row["interrupted"] and row["pose_error"] < 5 and
                  row["samples"] == (84 if move == "spin" else 48), row)
            if move == "spin":
                row["arc_deg"] = abs(math.degrees(sum(math.remainder(b-a, math.tau)
                                                       for a,b in zip(angles, angles[1:]))))
                check(row["arc_deg"] > 300 and row["pressure_count"] > 1, row)
            elif move == "charged":
                yield from field_check(True)
            else:
                check(row["pressure_count"] == 1, row)
            yield from wait(2)
        stage("roll_cancels_charge")
        before = get(sword, "attack_id")
        yield from wait(.25, "Heavy")
        inject("Heavy")
        inject("Roll")
        inject("Move")
        yield from wait(.1)
        data["charge_cancelled"] = get(hero, "rolling") and not get(hero, "charging")
        yield from wait(1.2)
        check(data["charge_cancelled"] and get(sword, "attack_id") == before, "charge cancel")
        for case in ("hit", "poise", "death"):
            stage("interrupt_" + case)
            yield from swing("light")
            yield from position(.1)
            if case == "poise":
                check(combat.apply_hit(knight, u.RTPSDamageKind.WEAPON, 0, 100), case)
            else:
                game.apply_damage(hero, 200 if case == "death" else 5, None, knight, u.DamageType)
            yield from wait(.12)
            row = data[case] = dict(staggered=combat.is_staggered(), broken=combat.is_guard_broken(),
                                    can_act=combat.can_act(), hp=hp(hero))
            check(not row["broken"] and row["staggered"] == (case == "poise") and
                  row["can_act"] == (case == "hit"), row)
            yield from wait(.95)
            row.update(stats(hero))
            check(row["interrupted"] and not row["samples"] and not row["damage_events"]
                  and combat.can_act() == (case != "death"), row)

    elif scenario in ("heavy", "charged", "spin"):
        stage("impact_" + scenario)
        center = hero.get_actor_location()
        # Test the rear part of the spin. Overhead strikes target the front.
        dx = 130 if scenario == "spin" else -145
        knight.set_actor_location(center + u.Vector(dx, 0, 67), False, True)
        yield from wait(.3)
        yield from swing(scenario)
        yield from finish_swing()
        data.update(stats(hero))
        data.update(hp=hp(knight), resolved=get(enemy, "resolved_strikes"))
        check(data["hp"] == {"heavy":53, "charged":32, "spin":61}[scenario] and
              data["resolved"] == data["damage_events"] == 1 and data["contacts"] > 1, data)
    elif scenario == "chain":
        # Open with a miss at long range and bring the knight into range during windup.
        # The first two hits must land before the knight's automated retaliation can resolve.
        stage("three_light_hits")
        yield from swing("light")
        yield from position(.12)
        knight.set_actor_location(hero.get_actor_location()+u.Vector(-150, 0, 67), False, True)
        for move, hp_after in (("light",66), ("returncut",34), ("finisher",0)):
            yield from position(.36)
            check(label(get(sword, "strike")) == move, str(get(sword, "strike")))
            attack_id = get(sword, "attack_id")
            inject("Attack")
            yield from until(lambda: hp(knight) == hp_after, "damage " + move, .5)
            row = data[move] = stats(hero)
            row["hp_after"] = hp(knight)
            check(row["damage_events"] == 1 and row["pose_error"] < 5, row)
            if hp_after:
                yield from until(lambda: get(sword, "attack_id") != attack_id, "chaining")
        yield from wait(.3)
        data.update(resolved=get(enemy, "resolved_strikes"), stamina=stamina(), result=str(get(state, "result")))
        check(data["resolved"] == 3 and get(state, "result") == u.RTPSDuelResult.VICTORY, data)
    else:
        hero.set_actor_location(knight.get_actor_location() + u.Vector(125, 0, -67), False, True)
        hero.set_actor_rotation(u.Rotator(pitch=0, yaw=180, roll=0), False)
        yield from wait(.4)

        def defend(name, expected, delay=0, smash=False, roll=False):
            stage(name)
            yield from until(lambda: not get(great, "attacking") and enemy.can_act(), "knight recovery")
            yield from wait(.12)
            before = get(combat, "resolved_strikes")
            start = now()
            check(knight.attack(smash), "knight attack")
            yield from wait(delay)
            if roll:
                inject("Move")
                inject("Roll")
            while get(combat, "resolved_strikes") == before:
                if not roll:
                    inject("Guard")
                check(now()-start < 1.4, ("no contact", stats(knight), hero.get_actor_location()))
                yield
            row = data[name] = dict(attack=get(great, "attack_id"), time=now()-start, hp=hp(hero),
                                    stamina=stamina(), defense=label(get(combat, "last_defense")),
                                    age=get(combat, "defense_age"), stagger=enemy.is_staggered(),
                                    counter=combat.has_counter(), broken=combat.is_guard_broken())
            check(row["defense"] == expected, row)
            # Keep sampling after the initial contact to catch double resolution.
            yield from wait(.28)
            row["resolutions"] = get(combat, "resolved_strikes")-before
            check(row["resolutions"] == 1, row)
            return row

        if scenario == "defense":
            block = yield from defend("front", "guard")
            check(block["stamina"] == 90 and block["hp"] == 100 and block["age"] > .16, block)
            parry = yield from defend("parry", "parry", block["time"]-.09)
            check(parry["stagger"] and 0 <= parry["age"] <= .16 and parry["hp"] == 100, parry)
            first = yield from defend("slam", "guard", smash=True)
            smash = yield from defend("no_parry", "guard", first["time"]-.09, True)
            check(0 <= smash["age"] <= .16 and not smash["stagger"] and smash["hp"] == 100, smash)
            yield from until(lambda: not get(great, "attacking"), "smash recovery")
            data["smash"] = stats(knight)
            check(data["smash"]["pressure_count"] == 1, data["smash"])
            hero.set_actor_rotation(u.Rotator(pitch=0, yaw=0, roll=0), False)
            rear = yield from defend("rear", "hit")
            check(rear["hp"] == 60 and rear["age"] >= 0, rear)
            hero.set_actor_rotation(u.Rotator(pitch=0, yaw=180, roll=0), False)
            yield from wait(1.8)
            check(stamina() == 100, stamina())
            for _ in range(6):
                check(combat.try_pay_action(u.RTPSActionCost.ATTACK), "setup break")
            broken = yield from defend("break", "guardbreak")
            check(broken["stamina"] == 0 and broken["hp"] == 60 and broken["broken"]
                  and not combat.is_staggered() and not combat.can_act(), broken)
            inject("Attack")
            yield from wait(.2)
            check(not get(sword, "attacking"), "action during break")
            yield from wait(1.25)
            yield from swing("light")
            data["recovered"] = combat.can_act() and not combat.is_guard_broken()
            check(data["recovered"], "recovered")
        else:
            perfect = scenario != "ordinary"
            lead = .085 if perfect else .245
            contact = report["defense"]["front"]["time"]
            row = yield from defend("roll", "perfectdodge" if perfect else "dodge", contact-lead, roll=True)
            check(row["hp"] == 100 and row["counter"] == perfect and
                  (0 <= row["age"] <= .14 if perfect else .14 < row["age"] <= .35), row)
            yield from until(lambda: not get(great, "attacking") and not get(hero, "rolling"), "roll end")
            data["evaded_swing"] = stats(knight)
            check(get(great, "grass_roots") > 0 and get(great, "damage_events") == 0, data)
            if scenario == "expire":
                yield from wait(1.55)
            yield from swing("light")
            enhanced = scenario == "perfect"
            data["counter_used"] = get(sword, "counter")
            check(not combat.has_counter() and data["counter_used"] == enhanced, data)
            yield from until(lambda: hp(knight) < 100, "riposte")
            data["knight_hp"] = hp(knight)
            check(hp(knight) == (52 if enhanced else 66), data)

    if scenario != "expire":
        stage("retry_" + scenario)
        if get(state, "result") == u.RTPSDuelResult.FIGHTING:
            game.apply_damage(hero, 200, None, knight, u.DamageType)
        yield from wait(.25)
        check(get(state, "decisions") == 1, "retry")
        inject("Retry")
    return data["attempt"]


def run():
    engine.set_editor_property("FixedFrameRate", 60.)
    engine.set_editor_property("bUseFixedFrameRate", True)
    previous = None
    for scenario in ("offense", "chain", "heavy", "charged", "spin", "defense", "ordinary", "perfect", "expire"):
        previous = yield from play(scenario, previous)


def finish(error=None):
    global runner
    runner = None
    if engine:
        engine.set_editor_property("FixedFrameRate", saved_rate)
        engine.set_editor_property("bUseFixedFrameRate", saved_fixed)
    report.update(result="FAIL" if error else "PASS", failedStep=report["step"] if error else None, error=error)
    stage(report["step"] if error else "complete")
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def tick(_):
    try:
        check(time.monotonic() < deadline, "PIE timeout")
        next(runner)
        return True
    except StopIteration:
        return finish()
    except Exception:
        return finish(traceback.format_exc())


try:
    stage("probe")
    helpers = runpy.run_path(str(saved.parent / "Tools" / "RTPSMeadowProbe.py"))
    probe = helpers["shader_probe"](u.load_asset("/Game/Materials/M_Grass3"), report)
    stage("load")
    check(levels.load_level("/Game/BossEncounter/Maps/L_BossMeadow"), "map")
    obj = u.find_object(None, '/Engine/Transient.UnrealEdEngine_0')
    saved_rate = get(obj, "FixedFrameRate")
    saved_fixed = get(obj, "bUseFixedFrameRate")
    engine = obj
    stage("ready")
    runner = run()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, 0.0)
except Exception:
    finish(traceback.format_exc())
