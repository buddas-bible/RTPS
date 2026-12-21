"""B04. Run with -ExecutePythonScript in a separate standalone PIE editor, without screenshots."""
from pathlib import Path
import json
import re
import time
import traceback
import unreal as u

saved = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))
out = saved / "BossTests" / "B04.json"
out.parent.mkdir(parents=True, exist_ok=True)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
game = u.GameplayStatics
deadline = time.monotonic() + 450
report = dict(stage="B04", result="RUNNING", screenshots=False, rounds=[], step="load")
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
                                   "grass_roots", "grass_pieces", "pose_error", "interrupted")}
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


def play(fps, previous):
    global engine
    while not ready() or ready() == previous:
        yield
    world = editor.get_game_world()
    state = game.get_game_state(world)
    hero = game.get_player_pawn(world, 0)
    knight = get(state, "ash_knight")
    pc = game.get_player_controller(world, 0)
    inputs = next(s for s in u.ObjectIterator(u.EnhancedInputLocalPlayerSubsystem) if s.get_world() == world)
    data = dict(attempt=ready(), fps=fps, initial=[hp(hero), hp(knight)])
    report["rounds"].append(data)
    data["map"] = game.get_current_level_name(world)
    check(data["map"] == "L_BossMeadow" and u.SystemLibrary.is_standalone(world), "standalone map")
    check(data["initial"] == [100, 100] and not get(state, "decisions"), "fresh encounter")
    for label, actor in (("hero", hero), ("knight", knight)):
        attrs = get(actor, "attributes")
        values = {name: get(get(attrs, name), "current_value") for name in ("health", "mana", "stamina", "poise")}
        data[label + "_spawn"] = values
        check(all(v == 100 for v in values.values()) and get(actor, "combat").can_act(), values)
    check(all(str(blade(a).get_attach_socket_name()) == "hand_r" for a in (hero, knight)), "hand attachment")
    actions = {name: u.load_asset("/Game/BossEncounter/Input/IA_Boss" + name)
               for name in ("Attack", "Retry", "Move")}
    context = u.load_asset("/Game/BossEncounter/Input/IMC_BossGameplay")
    data["keys"] = {row.action.get_name(): row.key.export_text() for row in context.default_key_mappings.mappings}
    check("LeftMouseButton" in data["keys"]["IA_BossAttack"] and data["keys"]["IA_BossRetry"] == "R", "bindings")

    def inject(name):
        v = u.Vector(0, 1, 0) if name == "Move" else u.Vector(1, 0, 0)
        inputs.inject_input_vector_for_action(actions[name], v, [], [])

    def now():
        return game.get_time_seconds(world)

    def wait(delay):
        t = now()
        while now() - t < delay:
            yield

    def distance():
        return (hero.get_actor_location() - knight.get_actor_location()).length()

    def start():
        before = get(blade(hero), "attack_id")
        inject("Attack")
        begin = now()
        while get(blade(hero), "attack_id") == before:
            check(now()-begin < .35, ("input rejected", stats(hero), hp(hero)))
            yield
        check(get(blade(hero), "attacking"), "no montage")

    def end(actor):
        begin = now()
        while get(blade(actor), "attacking"):
            check(now()-begin < 2, "montage timeout")
            yield
        yield

    def attack(label, hold=False):
        stage(str(fps) + "_" + label)
        before = hp(knight)
        yield from start()
        current = get(blade(hero), "attack_id")
        if hold:
            for _ in range(fps):
                inject("Attack")
                yield
            check(get(blade(hero), "attack_id") == current, "held input retriggered")
        yield from end(hero)
        record = data[label] = stats(hero)
        record["target_hp"] = [before, hp(knight)]
        check(not record["interrupted"] and record["samples"] == 36, record)
        check(record["pose_error"] < 5, ("pose mismatch", record))

    stage(str(fps) + "_clock")
    engine.set_editor_property("FixedFrameRate", float(fps))
    engine.set_editor_property("bUseFixedFrameRate", True)
    yield from wait(.5)
    t0 = now()
    for _ in range(10):
        yield
    data["measured_hz"] = 10 / (now()-t0)
    check(abs(data["measured_hz"]-fps) < 1, data["measured_hz"])
    if previous:
        data["reset_mask"] = cut_pixel(world, report["rounds"][0]["miss"]["first_root"])
        check(data["reset_mask"] == 0, "stale CutMap")
    yield from attack("miss", True)
    m = data["miss"]
    check(m["damage_events"] == 0 and hp(knight) == 100 and m["contacts"] == 0, m)
    check(m["grass_roots"] > 0 and m["grass_pieces"] == m["grass_roots"], m)
    m["cut_pixel"] = cut_pixel(world, m["first_root"])
    check(m["cut_pixel"] > 0, m)
    yield from attack("repeat")
    check(data["repeat"]["grass_roots"] == data["repeat"]["grass_pieces"] == 0, data["repeat"])
    # Put the target under the blade with overlapping XY. Keep the attacker on the ground.
    where = knight.get_actor_location()
    movement = knight.get_component_by_class(u.CharacterMovementComponent)
    movement.set_movement_mode(u.MovementMode.MOVE_FLYING)
    knight.set_actor_location(hero.get_actor_location() + hero.get_actor_forward_vector()*145 - u.Vector(0, 0, 410), False, True)
    yield from attack("above")
    check(not data["above"]["contacts"] and hp(knight) == 100, "vertical miss")
    knight.set_actor_location(where, False, True)
    movement.set_movement_mode(u.MovementMode.MOVE_WALKING)
    yield from wait(.7)
    stage("stagger_cancel")
    yield from start()
    yield from wait(.13)
    check(get(hero, "combat").apply_hit(knight, u.RTPSDamageKind.WEAPON, 0, 100), "stagger")
    yield from wait(1.0)
    data["cancel"] = stats(hero)
    check(data["cancel"]["interrupted"] and not data["cancel"]["damage_events"], data["cancel"])
    stage("teleport")
    begin = hero.get_actor_location()
    yield from start()
    yield from wait(.31)
    hero.set_actor_location(where + u.Vector(-350, 0, -68), False, True)
    yield from wait(.1)
    data["teleport"] = stats(hero)
    check(data["teleport"]["interrupted"] and not data["teleport"]["damage_events"] and hp(knight)==100, data["teleport"])
    hero.set_actor_location(begin, False, True)
    yield from wait(1.5)
    stage(str(fps) + "_approach")
    t0 = now()
    while distance() > 165:
        check(now() - t0 < 7, ("approach", distance()))
        inject("Move")
        yield
    yield from wait(.32)
    data["distance_cm"] = distance()
    data["locked"] = bool(get(pc, "lock_target"))
    check(not data["locked"] and 135 < data["distance_cm"] < 165, ("approach", data["distance_cm"]))
    yield from attack("first")
    first = data["first"]
    check(first["damage_events"] == 1 and first["contacts"] > 1 and first["target_hp"] == [100, 66], first)
    stage(str(fps) + "_counter")
    t0 = now()
    while not get(blade(knight), "attack_id"):
        check(now()-t0 < 2, "no counter")
        yield
    yield from end(knight)
    data["counter"] = counter = stats(knight)
    counter["target_hp"] = hp(hero)
    check(counter["damage_events"] == 1 and counter["contacts"] > 1 and hp(hero) == 60, counter)
    check(counter["grass_roots"] > 0 and counter["grass_pieces"] == counter["grass_roots"], counter)
    check(not counter["interrupted"] and counter["samples"] == 48 and counter["pose_error"] < 5, counter)
    stage(str(fps) + "_duel")
    results = u.RTPSDuelResult
    if fps == 30:
        yield from attack("second")
        check(hp(knight) == 32, hp(knight))
        yield from start()
        expected = results.VICTORY
    elif fps == 60:
        expected = results.DEFEAT
    else:
        # Independent lethal hits within one frame test the draw rule separately from the input duels.
        game.apply_damage(knight, 200, pc, hero, u.DamageType)
        game.apply_damage(hero, 200, None, knight, u.DamageType)
        expected = results.DEFEAT
    t0 = now()
    while get(state, "result") == results.FIGHTING:
        check(now()-t0 < 7, ("outcome timeout", hp(hero), hp(knight), stats(knight)))
        yield
    yield from wait(.25)
    data["outcome"] = str(get(state, "result"))
    data["decisions"] = get(state, "decisions")
    data["final_hp"] = [hp(hero), hp(knight)]
    check(get(state, "result") == expected and data["decisions"] == 1, data["outcome"])
    if fps == 120:
        check(data["final_hp"] == [0, 0], "trade")
    before = get(state, "last_attack_id")
    inject("Attack")
    yield from wait(.15)
    check(get(state, "last_attack_id") == before and get(state, "decisions")==1, "action after end")
    if fps != 120:
        stage(str(fps) + "_retry")
        inject("Retry")
    return data["attempt"]


def run():
    previous = None
    for rate in (30, 60, 120):
        previous = yield from play(rate, previous)
    counts = [r["miss"]["grass_roots"] for r in report["rounds"]]
    check(max(counts) == min(counts), ("restored roots", counts))
    stage("attack_ids")
    match = re.search(r'-RTPSRuntimeTestDir=(?:"([^"]+)"|(\S+))', u.SystemLibrary.get_command_line())
    check(match, "supply -RTPSRuntimeTestDir=<path> to collect the runtime events")
    log = Path(match[1] or match[2]) / "events.jsonl"
    events = [json.loads(line) for line in log.read_text(encoding="utf-8-sig").splitlines() if line.strip()]
    for trial in report["rounds"]:
        attempt = trial["attempt"].replace("-", "").strip("{}()").lower()
        rows = [e for e in events if e.get("attempt_id", "").lower() == attempt]
        check(sum(e["event"] == "duel_end" for e in rows) == 1, ("duel_end", attempt))
        for key in ("miss", "repeat", "above", "cancel", "teleport", "first", "counter"):
            swing = trial[key]
            same = [e for e in rows if e.get("attack_id") == str(swing["attack_id"])]
            counts = swing["event_counts"] = {name: sum(e["event"] == name for e in same)
                                              for name in ("weapon_trace", "damage_applied", "grass_cut")}
            check(counts["weapon_trace"] == 1 and counts["damage_applied"] == swing["damage_events"], swing)
            trace = next(e for e in same if e["event"] == "weapon_trace")
            check(int(trace["samples"]) == swing["samples"] and int(trace["contacts"]) == swing["contacts"], trace)
            check(trace["interrupted"].lower() == str(swing["interrupted"]).lower(), trace)
            check(sum(int(e["roots"]) for e in same if e["event"] == "grass_cut") == swing["grass_roots"], swing)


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
