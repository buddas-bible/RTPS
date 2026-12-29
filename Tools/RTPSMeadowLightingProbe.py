"""SH01. Test the saved post-process graph and its live MPC with numerical shader inputs."""
import unreal as u

ml = u.MaterialEditingLibrary
axes = ((1, 0, 0), (0, 1, 0), (0, 0, 1))


def prop(obj, name):
    return obj.get_editor_property(name)


def sources(mat, node):
    return {str(prop(pin, 'input_name')): source for pin, source in
            zip(prop(node, 'inputs'), ml.get_inputs_for_material_expression(mat, node))}


def build_lighting_probe(report):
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
    block = code[code.index('float lit ='):code.index('float3 cold =')]
    assert 'dot(NWorld.xyz,normalize(KeyDir.xyz))' in block and 'lightBand' in block
    assert 'lerp(cold,warm,lightBand)' in code and 'lerp(color,cel,Bands' in code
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
    output = custom(block + '\nreturn float3(0.5 + 0.5 * lit, lightBand, bright);',
                    KeyDir=selected, NWorld=node(u.MaterialExpressionVectorParameter, parameter_name='Axis'),
                    Feather=node(u.MaterialExpressionScalarParameter, parameter_name='Feather'),
                    KeyThreshold=node(u.MaterialExpressionScalarParameter, parameter_name='KeyThreshold'))
    assert ml.connect_material_property(output, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(probe)
    return probe


def read_bands(world, probe, threshold, feather):
    lib = u.RenderingLibrary
    mid = u.MaterialLibrary.create_dynamic_material_instance(world, probe)
    mid.set_scalar_parameter_value('Feather', feather)
    mid.set_scalar_parameter_value('KeyThreshold', threshold)
    rt = lib.create_render_target2d(world, 1, 1, u.TextureRenderTargetFormat.RTF_RGBA32F)
    values = []
    try:
        for axis in axes:
            mid.set_vector_parameter_value('Axis', u.LinearColor(*axis, 1))
            lib.draw_material_to_render_target(world, rt, mid)
            rgb = lib.read_render_target_raw_pixel(world, rt, 0, 0)
            values.append((2 * rgb.r - 1, rgb.g, rgb.b))
    finally:
        lib.release_render_target2d(rt)
    return dict(zip(('dot', 'band', 'bright'), zip(*values)))


def check_fallback(editor, probe, report):
    # The editor world is inaccessible once PIE starts.
    fallback = read_bands(editor.get_editor_world(), probe, .11, .17)
    report['editorFallback'] = fallback
    assert max(abs(a-b) for a, b in zip(fallback['dot'], axes[1])) < .002, fallback


def sample_lighting(editor, probe, row, report):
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

    def smooth(value, center):
        t = min(1, max(0, (value-center+width)/(2*width)))
        return t*t*(3-2*t)

    for i, expected in enumerate(target):
        assert abs(result['dot'][i]-expected) < .002, (row, result, target)
        assert abs(result['band'][i]-smooth(expected, threshold)) < .004, (row, result)
        assert abs(result['bright'][i]-smooth(expected, .79)) < .004, (row, result)


def check_lighting(report):
    rows = report['samples']
    stages = ('morning', 'sunset', 'moon_only')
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
