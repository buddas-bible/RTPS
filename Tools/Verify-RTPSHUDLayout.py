"""B07/B08 PIE entry point. The same Development probes run in packaged games."""
import json
import re
import time
import traceback
from pathlib import Path
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
deadline = time.monotonic() + 450
match = re.search(r'-RTPSRuntimeTestDir=(?:"([^"]+)"|(\S+))', u.SystemLibrary.get_command_line())
assert match, "supply -RTPSRuntimeTestDir=<path> and -RTPSHUDTest=edit"
folder = Path(match[1] or match[2])
events = folder / "events.jsonl"
start = events.stat().st_size if events.exists() else 0


def finish(error=None):
    if error:
        (folder / "pie-error.json").write_text(json.dumps(dict(result="FAIL", error=error)), encoding="utf8")
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def tick(_):
    try:
        if time.monotonic() > deadline:
            return finish("layout probe timeout")
        if events.exists():
            with events.open("rb") as stream:
                stream.seek(start)
                for line in stream:
                    if line.endswith(b"\n") and json.loads(line.decode("utf-8-sig"))["event"] == "layout_result":
                        return finish()
        return True
    except Exception:
        return finish(traceback.format_exc())


try:
    if not levels.load_level("/Game/BossEncounter/Maps/L_BossMeadow"):
        raise RuntimeError("map load")
    u.EditorPythonScripting.set_keep_python_script_alive(True)
    handle = u.register_ticker_callback(tick, .1)
    levels.editor_request_begin_play()
except Exception:
    finish(traceback.format_exc())
