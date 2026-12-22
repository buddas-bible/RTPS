"""Create missing B09 definitions once. Preserve designer edits on later runs."""
import unreal as u

folder = "/Game/BossEncounter/Patterns"
tools = u.AssetToolsHelpers.get_asset_tools()


def create(name, cls):
    if u.EditorAssetLibrary.does_asset_exist(folder + "/" + name):
        return u.load_asset(folder + "/" + name), False
    factory = u.DataAssetFactory()
    factory.set_editor_property("data_asset_class", cls)
    obj = tools.create_asset(name, folder, cls, factory)
    if not obj:
        raise RuntimeError(name)
    return obj, True


patterns, new = create("DA_Pattern", u.RTPSKnightPatterns)
if new:
    # strike, phase (0 shared), range in cm, angle, tracking, windup, recovery, weight, parry
    rows = [
        ("CLEAVE",       1,  0, 197,  80, .23, .43,  .85, 4, True),
        ("SMASH",        1,  0, 175,  45, .34, .68, 1.15, 3, False),
        ("SHOULDER",     0,  0, 222,  38, .21, .46,  .74, 2, True),
        ("THRUST",       0,175, 520,  32, .31, .68,  .94, 4, True),
        ("KNIGHT_SPIN",  0,  0, 185, 180, .12, .54, 1.12, 2, True),
        ("LEAP_SLAM",    0,225, 645,  60, .36, .62, 1.24, 3, False),
        ("FLAME_CLEAVE", 2,  0, 197,  85, .19, .38,  .69, 5, True),
        ("FLAME_SMASH",  2,  0, 175,  52, .30, .57,  .94, 4, False),
        ("DRAG_RUSH",    2,170, 710,  50, .28, .62, 1.05, 5, False),
    ]
    data = []
    for strike, *values in rows:
        entry = u.RTPSKnightPattern()
        entry.set_editor_property("strike", getattr(u.RTPSStrike, strike))
        for key, value in zip(("phase","near_cm","far_cm","half_angle","track_until","windup",
                               "recovery","weight","parryable"), values):
            entry.set_editor_property(key, value)
        data.append(entry)
    patterns.set_editor_property("patterns", data)
    if not u.EditorAssetLibrary.save_loaded_asset(patterns, False):
        raise RuntimeError("saving pattern set")
if len(patterns.get_editor_property("patterns")) != 9:
    raise RuntimeError("expected nine patterns")
encounter, new = create("DA_Encounter", u.RTPSKnightEncounter)
if new:
    encounter.set_editor_property("pattern_set", patterns)
    if not u.EditorAssetLibrary.save_loaded_asset(encounter, False):
        raise RuntimeError("saving encounter")
if encounter.get_editor_property("pattern_set") != patterns:
    raise RuntimeError("encounter pattern reference")
u.log("B09_DATA_READY")
