"""PIE lifecycle for the B10 blade, B11 ground fire, B12 inventory, B13 direction and B14 reward probes."""
import json
import re
import time
import traceback
from pathlib import Path
import unreal as u

levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
meadow = '-RTPSMeadowFireTest' in u.SystemLibrary.get_command_line()
result_event, last_case = ('fire_result', '3') if meadow else ('blade_result', '2')
if '-RTPSDirectionTest' in u.SystemLibrary.get_command_line():
    result_event, last_case = 'direction_result', '9'
if '-RTPSInventoryTest=' in u.SystemLibrary.get_command_line():
    result_event = 'inventory_result'
    last_case = 'restore' if '-RTPSInventoryTest=restore' in u.SystemLibrary.get_command_line() else 'retry'
reward = re.search(r'-RTPSRewardTest=(play|claim|restore)', u.SystemLibrary.get_command_line())
if reward:
    result_event = 'reward_result'
    last_case = 'pending' if reward[1] == 'play' else reward[1]
match = re.search(r'-RTPSRuntimeTestDir=(?:"([^"]+)"|(\S+))', u.SystemLibrary.get_command_line())
folder = Path(match[1] or match[2])
events = folder / 'events.jsonl'
deadline = time.monotonic() + 950
offset = 0


def stop(reason=None):
    if reason:
        (folder / 'pie-error.json').write_text(json.dumps(dict(error=reason)), encoding='utf8')
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def tick(_):
    global offset
    try:
        if time.monotonic() > deadline:
            return stop("PIE timeout")
        if not events.exists():
            return True
        with events.open('rb') as f:
            f.seek(offset)
            for line in f:
                if not line.endswith(b'\n'):
                    break
                offset += len(line)
                row = json.loads(line.decode('utf-8-sig'))
                if row['event'] == 'world_failed':
                    return stop(row['step'])
                if row['event'] == result_event:
                    if row['result'] != 'PASS':
                        return stop(row['failedStep'])
                    if row['case'] == last_case:
                        return stop()
        return True
    except Exception:
        return stop(traceback.format_exc())


u.EditorPythonScripting.set_keep_python_script_alive(True)
if levels.load_level('/Game/BossEncounter/Maps/L_BossMeadow'):
    levels.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, .15)
else:
    stop("map_load")
