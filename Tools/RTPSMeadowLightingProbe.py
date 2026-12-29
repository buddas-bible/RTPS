"""SH01/02. Recompile the saved selector and cel block against the live PIE collection."""
import math
from pathlib import Path
import unreal as u

ml = u.MaterialEditingLibrary
axes = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
stages = ('morning', 'sunset', 'moon_only')
controls = ('RampMorning', 'RampSunset', 'RampNight')


def prop(obj, name):
    return obj.get_editor_property(name)


def sources(mat, node):
    return {str(prop(pin, 'input_name')): source for pin, source in
            zip(prop(node, 'inputs'), ml.get_inputs_for_material_expression(mat, node))}


def build_lighting_probe(report, ramp):
    mat = u.load_asset('/Game/Art/Meadow/M_PP_Meadow')
    assert prop(u.load_asset('/Game/Art/Meadow/MI_PP_Meadow'), 'parent') == mat
    core = ml.get_material_property_input_node(mat, u.MaterialProperty.MP_EMISSIVE_COLOR)
    links = sources(mat, core)
    selector = links['KeyDir']
    inputs = sources(mat, selector)
    sky, key = inputs['SkyDir'], inputs['MeadowKey']
    assert isinstance(sky, u.MaterialExpressionSkyAtmosphereLightDirection) and prop(sky, 'light_index') == 0
    assert isinstance(key, u.MaterialExpressionCollectionParameter) and str(prop(key, 'parameter_name')) == 'KeyDir'
    collection = prop(key, 'collection')
    assert collection == u.load_asset('/Game/Materials/MPC_MeadowLighting')
    defaults = {str(prop(p, 'parameter_name')): prop(p, 'default_value') for p in prop(collection, 'vector_parameters')}
    assert defaults['KeyDir'].a == 0 and {'SunDir', 'MoonDir'} <= defaults.keys()
    assert prop(links['NWorld'], 'scene_texture_id') == u.SceneTextureId.PPI_WORLD_NORMAL
    for name in ('Feather', 'KeyThreshold', 'Bands'):
        assert str(prop(links[name], 'parameter_name')) == name

    # Recompile the exact selector and N.L / band expressions from the active
    # emissive path. Supply axis normals instead of reading the screen GBuffer.
    code = prop(core, 'code')
    block = code[code.index('float lit ='):code.index('float glow =')]
    assert 'dot(NWorld.xyz,normalize(KeyDir.xyz))' in block and 'lightBand' in block
    assert 'Texture2DSampleLevel(CelRamp,' in block and 'flat*tint' in block and 'lerp(color,cel,Bands' in code
    for name in (*controls, 'RampPhase'):
        assert prop(links[name], 'collection') == collection and str(prop(links[name], 'parameter_name')) == name
    texture = prop(links['CelRamp'], 'texture')
    assert texture == u.load_asset('/Game/Art/Meadow/T_MeadowCelRamp')
    assert not prop(texture, 'srgb') and prop(texture, 'filter') == u.TextureFilter.TF_BILINEAR
    assert prop(texture, 'address_x') == prop(texture, 'address_y') == u.TextureAddress.TA_CLAMP
    ramp.update(texture=texture.get_path_name(), samples=[], transitions=[], controls={})
    report.update(graph=dict(material=mat.get_path_name(), output=core.get_name(),
                             keySource=selector.get_name(), selector=prop(selector, 'code'),
                             mpc=collection.get_path_name(), skyIndex=0, shader=block.strip()),
                  samples=[], normalAxes=['+X', '+Y', '+Z'])
    probe = u.new_object(u.Material)
    probe.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)

    def node(cls, **values):
        n = ml.create_material_expression(probe, cls)
        n.set_editor_properties(values)
        return n

    def custom(text, **pins):
        names = []
        for name in pins:
            pin = u.CustomInput()
            pin.set_editor_property('input_name', name)
            names.append(pin)
        result = node(u.MaterialExpressionCustom, code=text, inputs=names,
                      output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
        for name, source in pins.items():
            assert ml.connect_material_expressions(source, '', result, name), name
        return result

    selected = custom(prop(selector, 'code'),
                      SkyDir=node(u.MaterialExpressionConstant3Vector, constant=u.LinearColor(0, 1, 0, 1)),
                      MeadowKey=node(u.MaterialExpressionCollectionParameter, collection=collection,
                                     parameter_name=prop(key, 'parameter_name')))
    # A neutral input surface isolates ramp color from scene exposure and ink.
    shader = 'float3 color=float3(.5,.5,.5); float lum=.5;\n' + block
    shader += '\nreturn ReadColor > .5 ? cel * .5 : float3(.5+.5*lit,lightBand,phase*.5);'
    params = {name: node(u.MaterialExpressionCollectionParameter, collection=collection, parameter_name=name)
              for name in (*controls, 'RampPhase')}
    output = custom(shader, **params, ReadColor=node(u.MaterialExpressionScalarParameter, parameter_name='ReadColor'),
                    CelRamp=node(u.MaterialExpressionTextureObject, texture=texture,
                                 sampler_type=prop(links['CelRamp'], 'sampler_type')),
                    KeyDir=selected, NWorld=node(u.MaterialExpressionVectorParameter, parameter_name='Axis'),
                    Feather=node(u.MaterialExpressionScalarParameter, parameter_name='Feather'),
                    KeyThreshold=node(u.MaterialExpressionScalarParameter, parameter_name='KeyThreshold'))
    assert ml.connect_material_property(output, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(probe)
    return probe


def read_bands(world, probe, threshold, feather, normals=axes):
    lib = u.RenderingLibrary
    mid = u.MaterialLibrary.create_dynamic_material_instance(world, probe)
    mid.set_scalar_parameter_value('Feather', feather)
    mid.set_scalar_parameter_value('KeyThreshold', threshold)
    rt = lib.create_render_target2d(world, 1, 1, u.TextureRenderTargetFormat.RTF_RGBA32F)
    values = []
    colors = []
    try:
        for axis in normals:
            mid.set_vector_parameter_value('Axis', u.LinearColor(*axis, 1))
            mid.set_scalar_parameter_value('ReadColor', 0)
            lib.draw_material_to_render_target(world, rt, mid)
            rgb = lib.read_render_target_raw_pixel(world, rt, 0, 0)
            values.append((2 * rgb.r - 1, rgb.g, 2 * rgb.b))
            mid.set_scalar_parameter_value('ReadColor', 1)
            lib.draw_material_to_render_target(world, rt, mid)
            rgb = lib.read_render_target_raw_pixel(world, rt, 0, 0)
            colors.append([2*rgb.r, 2*rgb.g, 2*rgb.b])
    finally:
        lib.release_render_target2d(rt)
    return dict(zip(('dot', 'band', 'phase'), zip(*values)), celRGB=colors)


def check_fallback(editor, probe, report):
    # The editor world is inaccessible once PIE starts.
    fallback = read_bands(editor.get_editor_world(), probe, .11, .17)
    report['editorFallback'] = fallback
    assert max(abs(a-b) for a, b in zip(fallback['dot'], axes[1])) < .002, fallback


def reference(phase, lit, threshold, feather, adjust):
    # Independently bilinear-filter the uncompressed, top-origin BGRA source.
    data = (Path(__file__).resolve().parents[1] / 'SourceArt/Meadow/T_MeadowCelRamp.tga').read_bytes()
    assert len(data) == 18+256*3*4 and data[2] == 2 and data[16:18] == bytes((32, 40))
    d = lit - threshold
    slope = min(2, max(.5, .17 / max(.003, feather)))
    x = min(255, max(0, 127.5 + 128*d*(1+(slope-1)*max(0, 1-1.5*abs(d)))))
    rgba = [0.0]*4
    for y in range(3):
        for col in (math.floor(x), math.floor(x)+1):
            weight = max(0, 1-abs(phase-y)) * (1-abs(x-col))
            if not weight:
                continue
            idx = 18+4*(y*256+col)
            for i, channel in enumerate((2, 1, 0, 3)):
                rgba[i] += weight*data[idx+channel]/255
    # The neutral test surface becomes 0.595 before the cel multiplier.
    rgb = [.595*max(0, 1+(2*v-1)*max(0, min(2, adjust[3])))*max(0, gain)+(1-rgba[3])*lift
           for v, gain, lift in zip(rgba[:3], adjust, (.02, .026, .045))]
    return rgba[3], rgb


def rgba(c):
    return (c.r, c.g, c.b, c.a)


def sample_ramp(world, probe, report, phase, threshold, width, override=False):
    mpc = u.load_asset('/Game/Materials/MPC_MeadowLighting')
    v = u.MaterialLibrary.get_vector_parameter_value
    params = [rgba(v(world, mpc, name)) for name in controls]
    adjust = [sum(max(0, 1-abs(phase-i))*p[j] for i, p in enumerate(params)) for j in range(4)]
    x, y, z, _ = rgba(v(world, mpc, 'KeyDir'))
    r = math.hypot(x, y)
    s = math.sqrt(1-threshold**2)
    normals = [(-x,-y,-z), (threshold*x-s*y/r, threshold*y+s*x/r, threshold*z), (x,y,z)]
    gpu = read_bands(world, probe, threshold, width, normals)
    entry = dict(phase=phase, adjust=adjust, gpu=gpu)
    if override:
        report['controls'][controls[phase]] = entry
    else:
        report['samples' if phase in (0,1,2) else 'transitions'].append(entry)
    errors = []
    for i, lit in enumerate((-1, threshold, 1)):
        assert abs(gpu['dot'][i]-lit) < .002 and abs(gpu['phase'][i]-phase) < .002, entry
        band, rgb = reference(phase, lit, threshold, width, adjust)
        errors.append(abs(gpu['band'][i]-band))
        errors.extend(abs(a-b) for a,b in zip(gpu['celRGB'][i], rgb))
    entry['maxError'] = max(errors)
    assert max(errors) < .008 and all(math.isfinite(x) for x in errors), entry
    return entry


def sample_lighting(editor, probe, row, report, ramp):
    world = editor.get_game_world()
    lights = {}
    for actor in u.GameplayStatics.get_all_actors_of_class(world, u.DirectionalLight):
        for tag in ('MeadowSun', 'MeadowMoon'):
            if actor.actor_has_tag(tag):
                vec = actor.get_component_by_class(u.DirectionalLightComponent).get_forward_vector()
                lights[tag] = (-vec.x, -vec.y, -vec.z)
    active = 'MeadowMoon' if row['stage'] == 'moon_only' else 'MeadowSun'
    target = lights[active]
    threshold, width = float(row['threshold']), float(row['feather'])
    result = read_bands(world, probe, threshold, width)
    report['samples'].append(dict(stage=row['stage'], turn=row['turn'], active=active, lights=lights,
                                  mpc=row['keyDir'], threshold=threshold, feather=width, gpu=result))

    phase = stages.index(row['stage'])
    if row['turn'] == 'none':
        sample_ramp(world, probe, ramp, phase, threshold, width)
    for i, expected in enumerate(target):
        assert abs(result['dot'][i]-expected) < .002, (row, result, target)
        band, _ = reference(phase, expected, threshold, width, (1,1,1,1))
        assert abs(result['band'][i]-band) < .008, (row, result)


def check_lighting(report):
    rows = report['samples']
    assert [(r['stage'], r['turn']) for r in rows] == [(s, t) for s in stages for t in ('none', 'sun', 'moon')]
    for idx, stage in enumerate(stages):
        base, sun, moon = rows[idx*3:idx*3+3]
        for trial, tag in ((sun, 'MeadowSun'), (moon, 'MeadowMoon')):
            for name, vec in base['lights'].items():
                expected = (-vec[0], -vec[1], vec[2]) if name == tag else vec
                assert max(abs(a-b) for a, b in zip(expected, trial['lights'][name])) < .002
            delta = abs(trial['gpu']['band'][0]-base['gpu']['band'][0])
            assert (delta > .95 if tag == base['active'] else delta < .002), (stage, tag, delta)
    report['result'] = 'PASS'


def check_controls(world, probe, report):
    """Exercise the live MPC after the B15 sequence. Wait for deferred uniform updates."""
    assert [s['phase'] for s in report['samples']] == [0,1,2]
    assert [s['phase'] for s in report['transitions']] == [.5,1.5]
    for row in report['samples']:
        shade, middle, lit = row['gpu']['celRGB']
        assert sum(shade) < sum(middle) < sum(lit), row
    morning, sunset, night = (s['gpu']['celRGB'][2] for s in report['samples'])
    assert sunset[0]-sunset[2] > morning[0]-morning[2] > 0 and night[2] > night[0], report
    mpc = u.load_asset('/Game/Materials/MPC_MeadowLighting')
    lib = u.MaterialLibrary
    original = lib.get_scalar_parameter_value(world, mpc, 'RampPhase')
    try:
        for phase, name in enumerate(controls):
            previous = lib.get_vector_parameter_value(world, mpc, name)
            try:
                lib.set_scalar_parameter_value(world, mpc, 'RampPhase', phase)
                lib.set_vector_parameter_value(world, mpc, name, u.LinearColor(.65, 1, 1, .5))
                yield
                yield
                trial = sample_ramp(world, probe, report, phase, .11, .17, True)
                base = report['samples'][phase]['gpu']['celRGB']
                colors = trial['gpu']['celRGB']
                assert colors[2][0] < base[2][0] and colors[0][1] > base[0][1], trial
            finally:
                lib.set_vector_parameter_value(world, mpc, name, previous)
    finally:
        lib.set_scalar_parameter_value(world, mpc, 'RampPhase', original)
    report['result'] = 'PASS'
