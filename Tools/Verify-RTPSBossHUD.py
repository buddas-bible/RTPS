"""B06. Run with -ExecutePythonScript in a separate standalone PIE editor, without screenshots."""
from pathlib import Path
import json
import math
import re
import time
import traceback
import unreal as u

saved = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir()))
out = saved / "BossTests" / "B06.json"
out.parent.mkdir(parents=True, exist_ok=True)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
game = u.GameplayStatics
deadline = time.monotonic() + 450
report = dict(stage="B06", result="RUNNING", screenshots=False, step="load")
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


def ready():
    world = editor.get_game_world()
    state = game.get_game_state(world) if world else None
    if isinstance(state, u.RTPSBossGameState) and get(state, "encounter_ready"):
        return get(state, "attempt_id").export_text()
    return None


ELEMENTS = ("HeroHP", "HeroMP", "Stamina", "BossHP", "BossPoise", "LockOn", "Effects",
            "Equipment", "Item", "Wind", "Objective", "CombatLog", "DamageNumbers", "Notification")


def run():
    while not ready():
        yield
    world = editor.get_game_world()
    state = game.get_game_state(world)
    hero = game.get_player_pawn(world, 0)
    knight = get(state, "ash_knight")
    pc = game.get_player_controller(world, 0)
    combat = get(hero, "combat")
    enemy = get(knight, "combat")
    report.update(map=game.get_current_level_name(world), attempt=ready(), snapshots={}, rebuilds=[])
    check(report["map"] == "L_BossMeadow" and u.SystemLibrary.is_standalone(world), "standalone")
    match = re.search(r'-RTPSRuntimeTestDir=(?:"([^"]+)"|(\S+))', u.SystemLibrary.get_command_line())
    check(match, "supply -RTPSRuntimeTestDir=<path>")
    log = Path(match[1] or match[2]) / "events.jsonl"
    inputs = next(s for s in u.ObjectIterator(u.EnhancedInputLocalPlayerSubsystem) if s.get_world() == world)
    actions = {n: u.load_asset("/Game/BossEncounter/Input/IA_Boss" + n)
               for n in ("Attack", "Roll", "LockOn", "Guard", "Retry")}
    resources = {"HeroHP": (hero,"health"), "HeroMP": (hero,"mana"), "Stamina": (hero,"stamina"),
                 "BossHP": (knight,"health"), "BossPoise": (knight,"poise")}

    def inject(name):
        inputs.inject_input_vector_for_action(actions[name], u.Vector(1,0,0), [], [])

    def until(predicate, why, seconds=3):
        start = game.get_time_seconds(world)
        while not predicate():
            check(game.get_time_seconds(world)-start < seconds, why)
            yield

    def wait(seconds):
        end = game.get_time_seconds(world) + seconds
        yield from until(lambda: game.get_time_seconds(world) >= end, "wait", seconds+1)

    def root():
        return get(pc, "meadow_hud")

    def roots():
        return u.WidgetLibrary.get_all_widgets_of_class(world, u.RTPSBossHUDRoot, True)

    def snapshot(name, hidden=False):
        stage(name)
        w = root()
        check(w and w.is_in_viewport() and list(roots()) == [w], ("roots", roots()))
        check(w.is_visible() != hidden, ("visibility", w.is_visible()))
        rows = report["snapshots"][name] = {}
        for key in ELEMENTS:
            panel = w.get_element_panel(key)
            check(panel and str(panel.get_name()).lower() == key.lower(), key)
            r = w.read_element(key)
            row = rows[key] = dict(value=r.value, maximum=r.maximum, text=r.text, visible=r.shown, fraction=r.fraction)
            check(r.shown == (not hidden and panel.is_visible()), (key,row))
            if key in resources:
                actor, attr = resources[key]
                base = get(actor, "attributes")
                value = get(get(base, attr), "current_value")
                maximum = get(get(base, "max_" + attr), "current_value")
                bars = [c for c in panel.get_all_children() if isinstance(c, u.ProgressBar)]
                check(len(bars) == 1 and r.shown != hidden and value == r.value and maximum == r.maximum and
                      r.text.split() == [str(math.ceil(value)), "/", str(math.ceil(maximum))] and
                      abs(r.fraction-value/maximum) < 1e-5 and
                      abs(get(bars[0], "percent")-value/maximum) < 1e-5, (key,row,value,maximum))
        pc.capture_meadow_hud(name)
        return rows

    stage("initial_root")
    engine.set_editor_property("FixedFrameRate", 60.)
    engine.set_editor_property("bUseFixedFrameRate", True)
    yield from wait(.35)
    check(root(), "no local HUD")
    report["root_class"] = root().get_class().get_path_name()
    check(report["root_class"].endswith("WBP_BossHUDRoot_C"), report["root_class"])
    first = snapshot("spawn")
    # Offscreen PIE can return an empty cached FGeometry. Resolve the fixed-size
    # CanvasPanel slots in logical units from the live viewport and its DPI scale.
    stage("layout")
    screen = u.WidgetLayoutLibrary.get_viewport_size(world)
    dpi = u.WidgetLayoutLibrary.get_viewport_scale(world)
    report["viewport"] = dict(pixels=list(screen.to_tuple()), dpi=dpi)
    report["canvas"] = [screen.x/dpi, screen.y/dpi]
    layout = report["layout"] = {}
    for key in ELEMENTS:
        if not first[key]["visible"]:
            continue
        slot = get(root().get_element_panel(key), "slot")
        anchors = slot.get_anchors()
        check(anchors.minimum == anchors.maximum, ("unexpected stretch", key))
        alignment = slot.get_alignment()
        offset = slot.get_position()
        width, height = slot.get_size().to_tuple()
        x = report["canvas"][0]*anchors.minimum.x + offset.x - alignment.x*width
        y = report["canvas"][1]*anchors.minimum.y + offset.y - alignment.y*height
        check(width > 0 and height > 0 and min(x, y) >= -1 and
              x+width <= report["canvas"][0]+1 and y+height <= report["canvas"][1]+1,
              ("outside viewport", key, x, y, width, height, report["canvas"]))
        for other, (a, b, w, h) in layout.items():
            check(min(x+width, a+w)-max(x, a) < 1 or min(y+height, b+h)-max(y, b) < 1,
                  ("overlap", key, other))
        layout[key] = [x, y, width, height]
    check(all(first[k]["visible"] and first[k]["text"] for k in
              ("Equipment","Item","Wind","Objective")), first)
    check(first["Item"]["value"] == 3 and not any(first[k]["visible"] for k in
          ("LockOn","Effects","CombatLog","DamageNumbers","Notification")), first)

    stage("lock")
    inject("LockOn")
    yield
    yield
    locked = snapshot("locked")
    check(get(pc, "lock_target") == knight and locked["LockOn"]["visible"], locked["LockOn"])
    slot = get(root().get_element_panel("LockOn"), "slot")
    report["marker_xy"] = list(slot.get_position().to_tuple())
    check(min(report["marker_xy"]) > 0, report["marker_xy"])
    inject("LockOn")
    yield
    yield
    free = snapshot("unlocked")
    check(not get(pc, "lock_target") and not free["LockOn"]["visible"] and free["BossHP"]["visible"], "unlock")

    stage("damage")
    check(combat.apply_hit(knight, u.RTPSDamageKind.WEAPON, 27, 15), "hit")
    check(combat.try_pay_action(u.RTPSActionCost.SPECIAL), "MP")
    yield
    hit = snapshot("hit")
    check(hit["HeroHP"]["value"] == 73 and hit["HeroMP"]["value"] == 75 and
          hit["CombatLog"]["value"] == 1 and "27" in hit["CombatLog"]["text"] and
          hit["DamageNumbers"]["visible"], hit)
    numbers = root().get_element_panel("DamageNumbers").get_all_children()
    report["damage_text"] = [str(c.get_text()) for c in numbers if c.is_visible()]
    check(report["damage_text"] == ["27"], report["damage_text"])
    check(combat.restore(16, 12), "restore")
    yield
    heal = snapshot("restored")
    check(heal["HeroHP"]["value"] == 89 and heal["HeroMP"]["value"] == 87 and
          heal["CombatLog"]["value"] == 1, "healing log")
    yield from wait(1.1)
    check(not snapshot("number_expired")["DamageNumbers"]["visible"], "damage number lifetime")

    stage("guard")
    inject("Guard")
    yield
    check(combat.is_guarding() and "가드" in snapshot("guarding")["Effects"]["text"], "guard tag")
    yield
    yield
    stage("roll")
    inject("Roll")
    yield from until(lambda: get(hero, "rolling"), "roll")
    roll = snapshot("rolling")
    check(roll["Stamina"]["value"] < 100 and combat.is_invulnerable() and
          "무적" in roll["Effects"]["text"], roll)
    yield from until(lambda: not combat.is_invulnerable(), "invulnerability")
    check(not snapshot("roll_expired")["Effects"]["visible"], "invulnerability remains")
    yield from until(lambda: not get(hero, "rolling"), "end roll")

    stage("stagger")
    check(combat.apply_hit(knight, u.RTPSDamageKind.WEAPON, 0, 100), "hero poise")
    check(enemy.apply_hit(hero, u.RTPSDamageKind.WEAPON, 0, 100), "boss poise")
    yield
    stun = snapshot("staggered")
    check(combat.is_staggered() and enemy.is_staggered() and stun["BossPoise"]["value"] == 0 and
          stun["Effects"]["value"] == 2 and stun["Notification"]["visible"] and
          stun["CombatLog"]["value"] == 1, stun)
    yield from wait(1.2)
    recovered = snapshot("stagger_expired")
    check(not recovered["Notification"]["visible"] and not recovered["Effects"]["visible"] and
          recovered["BossPoise"]["value"] == 100, recovered)

    stage("wind")
    mpc = u.load_asset("/Game/Materials/MPC_Wind")
    ml = u.MaterialLibrary
    old_dir = ml.get_vector_parameter_value(world, mpc, "WindDirection")
    old_strength = ml.get_scalar_parameter_value(world, mpc, "WindStrength")
    try:
        ml.set_vector_parameter_value(world, mpc, "WindDirection", u.LinearColor(0,1,0,0))
        ml.set_scalar_parameter_value(world, mpc, "WindStrength", 1.5)
        yield from wait(.2)
        wind = snapshot("wind_90")["Wind"]
        check(wind["value"] == 90 and "1.5" in wind["text"], wind)
        ml.set_scalar_parameter_value(world, mpc, "WindStrength", 0.)
        yield from wait(.2)
        calm = snapshot("calm")["Wind"]
        check("무풍" in calm["text"], calm)
    finally:
        ml.set_vector_parameter_value(world, mpc, "WindDirection", old_dir)
        ml.set_scalar_parameter_value(world, mpc, "WindStrength", old_strength)

    stage("buff")
    combat.grant_invulnerability(.8)
    yield
    buff = snapshot("buff_start")["Effects"]
    check(combat.is_invulnerable() and "무적" in buff["text"], buff)
    for i in range(5):
        old = root()
        pc.rebuild_meadow_hud()
        yield
        w = root()
        row = snapshot("rebuild_" + str(i+1))
        check(old != w and not old.is_in_viewport() and row["Effects"]["visible"] and
              row["CombatLog"]["value"] == 1 and get(w, "damage_updates") == 0, i)
        report["rebuilds"].append(dict(number=i+1, roots=len(roots()), name=w.get_name()))
    yield from until(lambda: not combat.is_invulnerable(), "buff expiration")
    check(not snapshot("buff_expired")["Effects"]["visible"], "buff stale")
    check(combat.apply_hit(knight, u.RTPSDamageKind.WEAPON, 9, 0), "hit after rebuild")
    yield
    after = snapshot("after_rebuild")
    report["log_updates_per_hit"] = get(root(), "damage_updates")
    check(report["log_updates_per_hit"] == 1 and after["CombatLog"]["value"] == 2 and
          after["CombatLog"]["text"].count("9 HP") == 1 and after["DamageNumbers"]["value"] == 1,
          after["CombatLog"])

    stage("hidden")
    pc.toggle_meadow_hud()
    yield
    check(not any(v["visible"] for v in snapshot("hidden", True).values()), "visible widgets")
    blade = get(hero, "blade")
    attack_id = get(blade, "attack_id")
    inject("Attack")
    yield from until(lambda: get(blade, "attack_id") != attack_id, "attack blocked")
    yield from until(lambda: not get(blade, "attacking"), "attack timeout")
    check(get(blade, "samples") == 36 and not get(blade, "interrupted"), "attack interrupted")
    inject("Roll")
    yield from until(lambda: get(hero, "rolling"), "roll blocked")
    report["hidden_actions"] = dict(attack_samples=get(blade, "samples"), rolling=get(hero, "rolling"))
    snapshot("hidden_roll", True)
    yield from until(lambda: not get(hero, "rolling"), "end hidden roll")
    check(combat.apply_hit(knight, u.RTPSDamageKind.WEAPON, 5, 0), "hidden damage")
    pc.toggle_meadow_hud()
    yield
    visible = snapshot("shown")
    check(visible["HeroHP"]["value"] == 75 and visible["CombatLog"]["value"] == 3, visible)

    stage("knight_damage")
    check(enemy.apply_hit(hero, u.RTPSDamageKind.WEAPON, 34, 25), "boss hit")
    yield
    boss = snapshot("boss_hit")
    check(boss["BossHP"]["value"] == 66 and boss["BossPoise"]["value"] == 75 and
          boss["CombatLog"]["value"] == 4, boss)
    check(enemy.apply_hit(hero, u.RTPSDamageKind.WEAPON, 90, 0), "finish")
    yield
    yield
    last = snapshot("victory")
    check(last["BossHP"]["value"] == 0 and "완료" in last["Objective"]["text"] and
          last["CombatLog"]["value"] == 5 and get(state,"decisions") == 1, last)

    stage("hud_snapshot")
    rows = [json.loads(line) for line in log.read_text(encoding="utf-8-sig").splitlines() if line.strip()]
    attempt = report["attempt"].replace("-","").strip("{}()").lower()
    events = [e for e in rows if e.get("attempt_id","").lower() == attempt]
    snapshots = [e for e in events if e["event"] == "hud_snapshot"]
    damage = [e for e in events if e["event"] == "damage_applied" and float(e["health_loss"]) > 0]
    report["event_count"] = len(snapshots)
    report["damage_events"] = len(damage)
    check(len(damage) == last["CombatLog"]["value"], "event count")
    check(len(snapshots) == len(report["snapshots"]) + 1, "snapshot count")
    for seq, e in enumerate(snapshots, 1):
        check(int(e["seq"]) == seq, ("order", e["step"]))
        if seq == 1:
            check(e["step"].lower() == "initial", e["step"])
            initial = json.loads(e["elements"])
            check(all(initial[k]["visible"] == first[k]["visible"] and
                      initial[k]["value"] == first[k]["value"] for k in ELEMENTS), "initial snapshot")
            continue
        live = report["snapshots"][e["step"].lower()]
        recorded = json.loads(e["elements"])
        for key in ELEMENTS:
            check(recorded[key]["visible"] == live[key]["visible"] and
                  abs(live[key]["value"]-recorded[key]["value"]) < .001 and
                  live[key]["text"] == recorded[key]["text"], (key, e["step"]))
    return report["attempt"]


def validate():
    previous = yield from run()
    stage("retry")
    world = editor.get_game_world()
    inputs = next(s for s in u.ObjectIterator(u.EnhancedInputLocalPlayerSubsystem) if s.get_world() == world)
    inputs.inject_input_vector_for_action(u.load_asset("/Game/BossEncounter/Input/IA_BossRetry"), u.Vector(1,0,0), [], [])
    del world, inputs
    while not ready() or ready() == previous:
        yield
    world = editor.get_game_world()
    w = get(game.get_player_controller(world,0), "meadow_hud")
    report["retry"] = dict(roots=len(u.WidgetLibrary.get_all_widgets_of_class(world, u.RTPSBossHUDRoot, True)),
                           logs=w.read_element("CombatLog").value, hp=w.read_element("HeroHP").value)
    check(report["retry"] == dict(roots=1,logs=0,hp=100), report["retry"])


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
    runner = validate()
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, 0.0)
except Exception:
    finish(traceback.format_exc())
