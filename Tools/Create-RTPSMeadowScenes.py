"""Author B13 shots in knight-local space and two seamless original meadow beds.
Run with UnrealEditor-Cmd -ExecutePythonScript in the transient Entry level.
"""
import array
import json
import math
from pathlib import Path
import random
import wave
import unreal as u

folder = "/Game/BossEncounter/Direction"
tools = u.AssetToolsHelpers.get_asset_tools()
actors = u.get_editor_subsystem(u.EditorActorSubsystem)
out = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "B13"
out.mkdir(exist_ok=True)
report = {}

# Time in seconds, position relative to the knight's feet, aim height.
shots = {
    "LS_MeadowMeet": [(0, 705, -270, 160, 152), (1.35, 485, -235, 110, 175),
                      (2.9, 310, -90, 137, 232)],
    "LS_MeadowIgnition": [(0, 502, 310, 180, 149), (1.4, 410, 405, 105, 118),
                          (2.8, 170, 480, 78, 205), (3.9, 300, 297, 102, 240),
                          (4.65, 340, 160, 119, 200), (5.5, 435, 180, 77, 85),
                          (6.5, 600, 330, 155, 145)],
    "LS_MeadowVictory": [(0, 455, -240, 115, 145), (1.6, 660, -485, 420, 110),
                         (4.2, 1190, -855, 1120, 20)]
}


def shot(name, keys):
    seq = u.load_asset(folder + "/" + name) if u.EditorAssetLibrary.does_asset_exist(folder + "/" + name) else None
    if not seq:
        seq = tools.create_asset(name, folder, u.LevelSequence, u.LevelSequenceFactoryNew())
    for old in seq.get_bindings():
        old.remove()
    seq.set_display_rate(u.FrameRate(30, 1))
    last = round(keys[-1][0] * 30)
    seq.set_playback_start(0)
    seq.set_playback_end(last)
    actor = actors.spawn_actor_from_class(u.CameraActor, u.Vector(), transient=True)
    try:
        binding = seq.add_possessable(actor)
        binding.set_display_name("Meadow camera")
        section = binding.add_track(u.MovieScene3DTransformTrack).add_section()
        section.set_range(0, last + 1)
        channels = section.get_channels_by_type(u.MovieSceneScriptingDoubleChannel)
        assert len(channels) >= 9
        for t, x, y, z, aim in keys:
            yaw = 180 + math.degrees(math.atan2(y, x))
            pitch = math.degrees(math.atan2(aim - z, math.hypot(x, y)))
            for channel, v in zip(channels, (x, y, z, 0, pitch, yaw, 1, 1, 1)):
                channel.add_key(u.FrameNumber(round(t * 30)), float(v))
        assert u.EditorAssetLibrary.save_loaded_asset(seq, False)
        report[name] = [last, len(keys)]
    finally:
        actors.destroy_actor(actor)


def ambience(name, night):
    # Circular crossfade of a filtered noise bed with sparse bird/insect calls.
    rate = 22050
    count = rate * 12
    rng = random.Random(131 if night else 130)
    low = high = 0.
    samples = []
    for i in range(count + rate):
        t = i / rate
        white = rng.uniform(-1, 1)
        low += .026 * (white - low)
        high += .23 * (white - high)
        air = (low + high * .13) * (.55 + .15 * math.cos(math.tau * t / 6))
        if night:
            tone = .021 * max(0, math.sin(t * 5)) ** 4 * max(0, math.sin(t * 95)) ** 2 * math.sin(24400 * t)
        else:
            p = t % 4.1
            tone = .032 * math.exp(-80 * (p - .6)**2) * math.sin(math.tau * (1630 * p + 590 * p**2))
        samples.append(air + tone)
    for i in range(rate):
        samples[i] = samples[i+count] * (1 - i / rate) + samples[i] * i / rate
    path = out / (name + ".wav")
    with wave.open(str(path), "wb") as f:
        f.setparams((1, 2, rate, 0, "NONE", "not compressed"))
        f.writeframes(array.array("h", (round(s * 30000) for s in samples[:count])).tobytes())
    task = u.AssetImportTask()
    task.filename = str(path)
    task.destination_path = folder
    task.automated = True
    task.replace_existing = True
    task.save = True
    tools.import_asset_tasks([task])
    sound = u.load_asset(folder + "/" + name)
    sound.set_editor_property("looping", True)
    assert u.EditorAssetLibrary.save_loaded_asset(sound, False)
    report[name] = sound.get_editor_property("duration")


for key, values in shots.items():
    shot(key, values)
ambience("S_MeadowDay", False)
ambience("S_MeadowNight", True)
(out / "assets.json").write_text(json.dumps(report, indent=2), encoding="utf8")
