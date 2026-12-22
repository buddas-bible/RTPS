"""B03 PIE integration test. Exercise gameplay APIs and Enhanced Input, never write attributes."""
from pathlib import Path
import json
import time
import traceback

import unreal as u


destination = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "BossTests" / "B03.json"
destination.parent.mkdir(parents=True, exist_ok=True)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
game = u.GameplayStatics
report = dict(stage="B03", result="RUNNING", screenshots=False, step="load", actors={}, events=[])
deadline = time.monotonic() + 180
runner = None


def stage(name):
    report["step"] = name
    destination.write_text(json.dumps(report, indent=2), encoding="utf-8")


def require(condition, detail):
    if not condition:
        raise AssertionError(detail)


def prop(obj, key):
    return obj.get_editor_property(key)


def value(actor, name):
    return prop(prop(prop(actor, "attributes"), name), "current_value")


def snapshot(actor):
    asc = prop(actor, "combat")
    data = {key: value(actor, key) for key in (
        "health", "max_health", "mana", "max_mana", "stamina", "max_stamina",
        "poise", "max_poise", "attack_bonus", "defense_bonus")}
    data.update(dead=asc.is_dead(), staggered=asc.is_staggered(),
                invulnerable=asc.is_invulnerable(), can_act=asc.can_act())
    return data


def validate(world, hero, knight):
    stage("attributes")
    report.update(map=game.get_current_level_name(world), standalone=u.SystemLibrary.is_standalone(world))
    require(report["map"] == "L_BossMeadow", "wrong level")
    actors = {"hero": hero, "knight": knight}
    require(prop(hero, "combat") != prop(knight, "combat"), "shared ASC")
    require(prop(hero, "attributes") != prop(knight, "attributes"), "shared attributes")
    now = lambda: game.get_time_seconds(world)

    def wait(seconds):
        end = now() + seconds
        while now() < end:
            yield

    def observe(label, event):
        def notify():
            # A Python multicast delegate must not hold a PIE world beyond EndPlay.
            report["events"].append(dict(actor=label, event=event, seconds=game.get_time_seconds(editor.get_game_world())))
        return notify

    listeners = []
    for label, actor in actors.items():
        asc = prop(actor, "combat")
        require(isinstance(asc, u.AbilitySystemComponent), "missing GAS component")
        for evt in ("on_died", "on_staggered"):
            callback = observe(label, evt)
            # Keep the UE Python delegate wrapper alive until this PIE attempt ends.
            # Retaining just the Python callable can lose notifications during GC.
            binding = prop(asc, evt)
            binding.add_callable(callback)
            listeners.append((binding, callback))
        initial = snapshot(actor)
        report["actors"][label] = dict(initial=initial, component=asc.get_class().get_name())
        for k in ("health", "mana", "stamina", "poise"):
            require(initial[k] == initial["max_" + k] == 100, initial)
        require(initial["attack_bonus"] == initial["defense_bonus"] == 0 and initial["can_act"], initial)

    costs = u.RTPSActionCost
    kind = u.RTPSDamageKind
    inputs = next(s for s in u.ObjectIterator(u.EnhancedInputLocalPlayerSubsystem) if s.get_world() == world)
    actions = {k: u.load_asset("/Game/BossEncounter/Input/IA_Boss" + k) for k in ("Move", "Sprint", "Roll")}

    def inject(name):
        vector = u.Vector(0, 1, 0) if name == "Move" else u.Vector(1, 0, 0)
        inputs.inject_input_vector_for_action(actions[name], vector, [], [])

    stage("grounded")
    movement = hero.get_component_by_class(u.CharacterMovementComponent)
    # After world partition streaming the first frames can exceed the entire dodge window.
    stable = 0
    while stable < 6:
        previous = now()
        yield
        stable = stable + 1 if movement.is_moving_on_ground() and 0 < now() - previous < .1 else 0
    stage("roll_cost")
    combat = prop(hero, "combat")
    for action in [costs.ATTACK] * 4 + [costs.GUARD]:
        require(combat.try_pay_action(action), "setup cost rejected")
    roll = report["roll"] = dict(before=value(hero, "stamina"), delay=prop(combat, "stamina_delay"))
    require(roll["before"] == 30 and value(knight, "stamina") == 100, roll)
    requested = now()
    inject("Roll")
    while not prop(hero, "rolling"):
        require(now() - requested < .5, "roll not started")
        yield
    spent = now()
    roll.update(first=prop(hero, "rolling"), start_delay=spent-requested, remaining=value(hero, "stamina"),
                invulnerable=combat.is_invulnerable())
    require(roll["first"] and roll["remaining"] == 10 and roll["invulnerable"], roll)
    require(not combat.apply_hit(knight, kind.WEAPON, 30, 25), "roll invulnerability missing")
    require(value(hero, "health") == 100 and value(hero, "poise") == 100, snapshot(hero))
    while combat.is_invulnerable():
        require(now() - spent < 1.0, "roll immunity timeout")
        yield
    roll["immunity_elapsed"] = now() - spent
    require(.30 <= roll["immunity_elapsed"] < .5, roll)
    while prop(hero, "rolling"):
        require(now() - spent < 1.0, "roll timeout")
        yield
    require(not combat.is_invulnerable(), "roll immunity leaked")
    # Second press after the actual motion ends, before regeneration. Only the cost can reject it.
    inject("Roll")
    yield from wait(.10)
    roll.update(second=prop(hero, "rolling"), before_regen=value(hero, "stamina"),
                second_elapsed=now()-spent, grounded=movement.is_moving_on_ground())
    require(roll["grounded"] and not roll["second"] and roll["before_regen"] == 10, roll)
    while value(hero, "stamina") == 10:
        require(now() - spent < 2, "no recovery")
        yield
    roll.update(regen_elapsed=now()-spent, first_recovery=value(hero, "stamina"))
    require(roll["regen_elapsed"] >= roll["delay"] - .1 and roll["first_recovery"] > 10, roll)
    yield from wait(2.6)
    require(value(hero, "stamina") == 100, "stamina not capped")

    stage("sprint")
    inject("Sprint")
    yield from wait(.2)
    require(value(hero, "stamina") == 100, "stationary sprint")
    start = now()
    while now() - start < .65:
        inject("Move")
        inject("Sprint")
        yield
    sprint = report["sprint"] = dict(speed=hero.get_velocity().length(), after=value(hero, "stamina"))
    require(sprint["speed"] > 500 and 0 < sprint["after"] < 100, sprint)
    yield from wait(.4)
    sprint["in_delay"] = value(hero, "stamina")
    require(sprint["after"] == sprint["in_delay"], sprint)
    yield from wait(1.3)
    require(value(hero, "stamina") == 100, snapshot(hero))

    for label, actor in actors.items():
        source = knight if actor == hero else hero
        asc = prop(actor, "combat")
        data = report["actors"][label]
        stage(label + "_resources")
        require(asc.try_pay_action(costs.ATTACK), "attack cost")
        require(asc.try_pay_action(costs.GUARD), "guard cost")
        data["after_attack_guard"] = value(actor, "stamina")
        require(data["after_attack_guard"] == 75, data)
        data["specials"] = [asc.try_pay_action(costs.SPECIAL) for _ in range(5)]
        require(data["specials"] == [True]*4 + [False] and value(actor, "mana") == 0, data)
        require(asc.restore(0, 140) and value(actor, "mana") == 100, data)
        stage(label + "_damage")
        hp = data["hp"] = [value(actor, "health")]
        require(game.apply_damage(actor, 30, source.get_controller(), source, u.DamageType) == 30, "weapon")
        hp.append(value(actor, "health"))
        require(asc.restore(50, 0), "healing")
        hp.append(value(actor, "health"))
        asc.grant_invulnerability(.25)
        require(asc.is_invulnerable(), "no immunity tag")
        require(game.apply_damage(actor, 30, None, None, u.RTPSFireDamageType) == 0, "fire while immune")
        hp.append(value(actor, "health"))
        require(hp == [100, 70, 100, 100], hp)
        yield from wait(.40)
        require(not asc.is_invulnerable(), "immunity expired")
        data["fire_damage"] = game.apply_damage(actor, 12, None, None, u.RTPSFireDamageType)
        require(data["fire_damage"] == 12 and value(actor, "health") == 88, data["fire_damage"])
        require(asc.restore(12, 0), "heal after fire")
        stage(label + "_stagger")
        require(asc.apply_hit(source, kind.WEAPON, 0, 40), "partial poise hit")
        data["poise_before_break"] = value(actor, "poise")
        require(data["poise_before_break"] == 60 and asc.can_act() and value(actor, "health") == 100, label)
        start_stagger = now()
        require(asc.apply_hit(source, kind.WEAPON, 0, 60), "poise break")
        broken = data["broken"] = snapshot(actor)
        require(broken["staggered"] and not broken["dead"] and not broken["can_act"]
                and broken["health"] == 100 and broken["poise"] == 0, broken)
        require(not asc.try_pay_action(costs.ATTACK), "attack while staggered")
        if actor == hero:
            inject("Roll")
            yield from wait(.15)
            require(not prop(hero, "rolling"), "roll while staggered")
        duration = prop(asc, "stagger_duration")
        while asc.is_staggered():
            require(now() - start_stagger < duration + .5, "stagger timeout")
            yield
        data["stagger_elapsed"] = now() - start_stagger
        require(abs(data["stagger_elapsed"] - duration) < .15, data["stagger_elapsed"])
        data["recovered"] = snapshot(actor)
        require(asc.can_act() and value(actor, "poise") == 100 and value(actor, "health") == 100, data["recovered"])

    # Finish both independently, with source-less fire for the second terminal hit.
    for label, actor in (("knight", knight), ("hero", hero)):
        stage(label + "_death")
        asc = prop(actor, "combat")
        data = report["actors"][label]
        damage_type = u.DamageType if actor == knight else u.RTPSFireDamageType
        amount = game.apply_damage(actor, 120, None, hero if actor == knight else None, damage_type)
        data["hp"].append(value(actor, "health"))
        require(amount == 100 and data["hp"] == [100, 70, 100, 100, 0], (amount, data["hp"]))
        require(not asc.apply_hit(None, kind.FIRE, 120, 100) and not asc.restore(50, 0), "post-death effects")
        require(not asc.try_pay_action(costs.GUARD), "post-death action")
        yield from wait(.15)
        data["final"] = snapshot(actor)
        require(asc.is_dead() and not asc.can_act() and not asc.is_staggered() and value(actor, "health") == 0, data)
        for evt in ("on_died", "on_staggered"):
            count = sum(e["event"] == evt and e["actor"] == label for e in report["events"])
            data[evt] = count
            require(count == 1, (label, evt, count))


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
        require(time.monotonic() < deadline, "PIE timeout")
        if runner is None:
            world = editor.get_game_world()
            state = game.get_game_state(world) if world else None
            if not isinstance(state, u.RTPSBossGameState) or not prop(state, "encounter_ready"):
                return True
            runner = validate(world, game.get_player_pawn(world, 0), prop(state, "ash_knight"))
        next(runner)
        return True
    except StopIteration:
        runner = None
        return finish()
    except Exception:
        runner = None
        return finish(traceback.format_exc())


try:
    stage("load")
    require(levels.load_level("/Game/BossEncounter/Maps/L_BossMeadow"), "level")
    stage("ready")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    levels.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, 0.0)
except Exception:
    finish(traceback.format_exc())
