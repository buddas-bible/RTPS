"""B15 and SH01-06. Numeric probes only. No scene capture or viewport readback."""
import json
import re
import sys
import time
import traceback
from pathlib import Path

import unreal as u

sys.path.insert(0, str(Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir())) / "Tools"))
try:
    from RTPSGrassFireProbe import build_probe, read_state
    import RTPSMeadowLeafProbe as leaf
    import RTPSMeadowGroundProbe as ground
    import RTPSMeadowContourProbe as contour
    import RTPSMeadowMotionProbe as motion
    from RTPSMeadowLightingProbe import (build_lighting_probe, check_fallback, sample_lighting,
                                         check_lighting, sample_ramp, check_controls)
finally:
    sys.path.pop(0)

args = u.SystemLibrary.get_command_line()
match = re.search(r'-RTPSRuntimeTestDir=(?:"([^"]+)"|(\S+))', args)
folder = Path(match[1] or match[2])
events = folder / 'events.jsonl'
levels = u.get_editor_subsystem(u.LevelEditorSubsystem)
editor = u.get_editor_subsystem(u.UnrealEditorSubsystem)
deadline = time.monotonic() + 480
points = dict(normal=u.Vector(-350, 50, 100), dry=u.Vector(-350, 550, 100))
report = dict(result="RUNNING", failedStep=None, gpu=[], samples=[], screenshots=False, visualQuality="NOT_RUN")
lighting = report['SH01'] = dict(result='RUNNING')
ramp = report['SH02'] = dict(result='RUNNING', normals=['shadow', 'threshold', 'highlight'])
blades = report['SH03'] = dict(result='RUNNING')
soil = report['SH04'] = dict(result='RUNNING')
duel = report['SH05'] = dict(result='RUNNING')
stability = report['SH06'] = dict(result='RUNNING')
poses, dark = [], {}
control_test = None
offset = 0
step = 'load'
probe = None


def stop(error=None):
    if error and stability['result'] == 'RUNNING':
        stability.update(result='FAIL', failedStep=step)
    if error and duel['result'] == 'RUNNING':
        duel.update(result='FAIL', failedStep=step)
    if error and soil['result'] == 'RUNNING':
        soil.update(result='FAIL', failedStep=step)
    if error and blades['result'] == 'RUNNING':
        blades.update(result='FAIL', failedStep=step)
    if control_test:
        control_test.close()
    if error and ramp['result'] == 'RUNNING':
        ramp.update(result='FAIL', failedStep=step)
    if error and lighting['result'] == 'RUNNING':
        lighting.update(result='FAIL', failedStep=step)
    report.update(result="FAIL" if error else "PASS", failedStep=step if error else None, error=error)
    (folder / 'observations.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    if levels.is_in_play_in_editor():
        levels.editor_request_end_play()
    u.EditorPythonScripting.set_keep_python_script_alive(False)
    return False


def sample_grass(stage):
    world = editor.get_game_world()
    grid = next(o for o in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if o.get_outer() == world)
    maps = set()
    for c in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if c.get_world() != world or not c.get_instance_count():
            continue
        mesh = c.get_editor_property('static_mesh')
        if not mesh or mesh.get_name() != 'SM_Grass':
            continue
        material = c.get_material(0)
        if isinstance(material, u.MaterialInstanceDynamic):
            maps.add(material.get_texture_parameter_value('GrassTypeMap'))
    assert len(maps) == 1 and None not in maps, str(maps)
    values = read_state(probe, world, maps.pop(), points)
    result = dict(stage=stage)
    report["gpu"].append(result)
    for label, pos in points.items():
        cell = grid.get_grass_map_sample(pos)
        result[label] = dict(kind=cell.type.name.lower(), source=cell.source.name, byte=round(255*values[label]))
        assert result[label]["kind"] == label and result[label]["byte"] == dict(normal=85, dry=170)[label], result


def finish_controls(world):
    global step
    yield from check_controls(world, light_probe, ramp)
    step = 'SH04_ground_states'
    night = next(r for r in report['samples'] if r['stage'] == 'mass_fire')
    yield from ground.finish(world, ground_probe, soil, night, points, unpainted)


def tick(_):
    global offset, step, control_test
    try:
        if time.monotonic() > deadline:
            return stop('timeout')
        if control_test:
            try:
                next(control_test)
                return True
            except StopIteration:
                return stop()
        if not events.exists():
            return True
        with events.open('rb') as f:
            f.seek(offset)
            for line in f:
                if not line.endswith(b'\n'):
                    break
                offset += len(line)
                row = json.loads(line.decode('utf-8-sig'))
                if row['event'] == 'blade_motion':
                    poses.append(row)
                if row['event'] == 'meadow_pass':
                    step = 'SH05_binding'
                    assert int(row['count']) == 1 and row['parent'] == duel['parent']
                    duel['activePasses'] = int(row['count'])
                if row['event'] == 'world_failed':
                    step = row['step']
                    return stop('world setup')
                if row['event'] == 'lighting_sample':
                    step = 'SH02_' + row['stage'] + '_' + row['turn']
                    sample_lighting(editor, light_probe, row, lighting, ramp)
                if row['event'] == 'ramp_transition':
                    step = 'SH02_transition_' + row['stage']
                    sample_ramp(editor.get_game_world(), light_probe, ramp, round(float(row['phase']), 4),
                                float(row['threshold']), float(row['feather']))
                if row['event'] == 'visual_sample':
                    report['samples'].append(row)
                    if row['preset'] == '1':
                        step = 'gpu_' + row['stage']
                        sample_grass(row['stage'])
                        world = editor.get_game_world()
                        step = 'SH05_contour_' + row['stage']
                        dark[row['stage']] = contour.sample(world, contour_probe, duel, row)
                        if row['stage'] != 'mass_fire':
                            step = 'SH04_palette'
                            ground.palette(world, ground_probe, soil, row, points)
                        if row['stage'] == 'morning':
                            step = 'SH03_geometry'
                            leaf.sample_shape(world, leaf_probes, blades, points['normal'])
                        step = 'SH03_light_' + row['stage']
                        leaf.sample_light(world, leaf_probes, blades, row['stage'], points['normal'])
                if row['event'] == 'visual_result':
                    step = row['failedStep']
                    if row['result'] != 'PASS':
                        return stop(row)
                    step = 'SH01_rotation_matrix'
                    check_lighting(lighting)
                    step = 'SH03_transmission'
                    leaf.finish(blades)
                    step = 'matrix'
                    assert row['map'].endswith('L_BossMeadow')
                    expected = {'morning': (6, 0, -15, 1), 'sunset': (3, 0, -4, -.2),
                                'moon_only': (0, .45, 20, -.62), 'mass_fire': (0, .45, 20, -.62)}
                    samples = report['samples']
                    assert [(r['stage'], r['preset']) for r in samples] == [(s, p) for s in expected for p in ('1', '2')]
                    assert [r['stage'] for r in report['gpu']] == list(expected)
                    for key in ('eye', 'view'):
                        assert len({r[key] for r in samples}) == 1
                    assert len({r['boss_hp_bounds'] for r in samples}) == 2
                    for r in samples:
                        step = 'lighting_' + r['stage']
                        for name, value in zip(('sun', 'moon', 'pitch', 'exposure'), expected[r['stage']]):
                            assert abs(float(r[name])-value) < .002, r
                        assert float(r['night']) == float(r['stage'] in ('moon_only', 'mass_fire'))
                        assert float(r['flame']) == float(r['stage'] == 'mass_fire')
                        assert float(r['windup']) == 1 and float(r['bands']) > .6 and float(r['ink']) > 0
                    step = 'SH05_matrix'
                    assert duel['activePasses'] == 1 and [r['stage'] for r in duel['samples']] == list(expected)
                    duel['result'] = 'PASS'
                    step = 'SH06_coverage'
                    table = motion.widths(editor.get_game_world(), motion_probe, stability)
                    step = 'SH06_motion_and_tip'
                    motion.check_motion(poses, table, dark, stability)
                    step = 'SH02_controls'
                    control_test = finish_controls(editor.get_game_world())
                    return True
        return True
    except Exception:
        return stop(traceback.format_exc())


u.EditorPythonScripting.set_keep_python_script_alive(True)
try:
    probe = build_probe()
    step = 'SH02_graph'
    light_probe = build_lighting_probe(lighting, ramp)
    step = 'SH03_graph'
    leaf_probes = leaf.build(blades)
    step = 'SH04_graph'
    ground_probe = ground.build(soil)
    step = 'SH05_graph'
    contour_probe = contour.build(duel)
    step = 'SH06_graph'
    motion_probe = motion.build()
    step = 'load_map'
    if not levels.load_level('/Game/BossEncounter/Maps/L_BossMeadow'):
        raise RuntimeError('level load')
    step = 'SH04_unpainted'
    unpainted = ground.unpainted_cells(editor.get_editor_world())
    soil['unpaintedCellCount'] = len(unpainted)
    step = 'SH01_editor_fallback'
    check_fallback(editor, light_probe, lighting)
    step = 'start_pie'
    levels.editor_request_begin_play()
    handle = u.register_ticker_callback(tick, 0.0)
except Exception:
    stop(traceback.format_exc())
