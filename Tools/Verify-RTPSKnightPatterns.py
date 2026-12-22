"""B09. Start PIE only after the UE Automation selection test has run."""
import json
import re
import time
import traceback
from pathlib import Path
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
match = re.search(r'-RTPSRuntimeTestDir=(?:"([^"]+)"|(\S+))', u.SystemLibrary.get_command_line())
folder = Path(match[1] or match[2])
events = folder / 'events.jsonl'
editor_log = folder / 'editor.log'
deadline = time.monotonic() + 150
started = False
unit_passed = False
offset = 0


def stop(error=None):
    if error:
        (folder / 'pie-error.json').write_text(json.dumps(dict(error=error)), encoding='utf8')
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def tick(_):
    global offset, started, deadline, unit_passed
    try:
        if time.monotonic() > deadline:
            return stop('PIE pattern timeout' if started else 'selection automation timeout')
        if not events.exists():
            return True
        # The test writes pattern_unit inside RunTest. Automation can still
        # tear down a PIE world until its test session has actually ended.
        if unit_passed and not started:
            if not editor_log.exists() or b'Automation Test Queue Empty' not in editor_log.read_bytes():
                return True
            started = True
            deadline = time.monotonic() + 650
            if not levels.load_level('/Game/BossEncounter/Maps/L_BossMeadow'):
                return stop('map_load')
            levels.editor_request_begin_play()
            return True
        with events.open('rb') as f:
            f.seek(offset)
            for line in f:
                if not line.endswith(b'\n'):
                    break
                offset += len(line)
                row = json.loads(line.decode('utf-8-sig'))
                if row['event'] == 'pattern_unit' and not started:
                    if row['result'] != 'PASS':
                        return stop('pattern_unit')
                    unit_passed = True
                    break
                if row['event'] == 'world_failed':
                    return stop(row['step'])
                if row['event'] == 'pattern_result':
                    if row['result'] != 'PASS':
                        return stop(row['failedStep'])
                    if row['case'] == '3':
                        return stop()
        return True
    except Exception:
        return stop(traceback.format_exc())


u.EditorPythonScripting.set_keep_python_script_alive(True)
handle = u.register_ticker_callback(tick, .15)
