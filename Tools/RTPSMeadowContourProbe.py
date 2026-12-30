"""SH05. Run the connected duel shader on controlled depth and stencil samples."""
import math
import unreal as u
from RTPSMeadowLightingProbe import ml, prop, sources, controls

# Name, stencil, custom Z, neighboring stencil deltas at 1/2 px, positive depth gap,
# windup, flame. Negative controls model sky, unrelated tags and an occluder.
cases = [
    ('meadow', 0, 0, 0, 0, 0, 0, 0),
    ('foreign', 210, 700, 1, 1, 100, 1, 1),
    ('hidden', 214, 800, 1, 1, 100, 1, 1),
    ('hero', 211, 700, 1, 0, 0, 0, 0),
    ('heroTell', 211, 700, 1, 0, 0, 1, 1),
    ('heroSword', 213, 700, 1, 0, 0, 0, 0),
    ('heroFire', 213, 700, 1, 0, 0, 1, 1),
    ('knight', 212, 700, 0, 0, 0, 0, 0),
    ('depth', 212, 700, 0, 0, 100, 0, 0),
    ('id', 212, 700, 1, 0, 0, 0, 0),
    ('both', 212, 700, 1, 0, 100, 0, 0),
    ('second', 212, 700, 0, 1, 0, 0, 0),
    ('warning', 212, 700, 0, 1, 0, 1, 0),
    ('steel', 214, 700, 0, 0, 0, 0, 0),
    ('fire', 214, 700, 0, 0, 0, 0, 1),
    ('tip', 214, 700, 1, 1, 100, 1, 0),
    ('litTip', 214, 700, 1, 1, 100, 1, 1),
]


def build(report):
    mat = u.load_asset('/Game/Art/Meadow/M_PP_Meadow')
    shared = u.load_asset('/Game/Art/Meadow/MI_PP_Meadow')
    duel = u.load_asset('/Game/BossEncounter/Direction/MI_PP_MeadowDuel')
    assert prop(duel, 'parent') == shared and prop(shared, 'parent') == mat
    assert ml.get_material_instance_static_switch_parameter_value(duel, 'DuelContours')
    assert not ml.get_material_instance_static_switch_parameter_value(shared, 'DuelContours')
    core = ml.get_material_property_input_node(mat, u.MaterialProperty.MP_EMISSIVE_COLOR)
    pins = sources(mat, core)
    switch = pins['DuelMask']
    assert str(prop(switch, 'parameter_name')) == 'DuelContours'
    stencil, off = ml.get_inputs_for_material_expression(mat, switch)
    assert prop(stencil, 'scene_texture_id') == u.SceneTextureId.PPI_CUSTOM_STENCIL
    assert prop(off, 'r') == -1 and not prop(switch, 'default_value')
    for k in ('Windup', 'Flaming', 'Dusk', 'Night', 'Ink'):
        assert str(prop(pins[k], 'parameter_name')) == k
    assert prop(pins['ZHero'], 'scene_texture_id') == u.SceneTextureId.PPI_CUSTOM_DEPTH
    assert prop(pins['ZScene'], 'scene_texture_id') == u.SceneTextureId.PPI_SCENE_DEPTH
    report.update(parent=duel.get_path_name(), sharedDuel=False, samples=[],
                  method='GPU material code with synthetic scene inputs, no viewport readback')

    # Supply the reductions of the neighbor lookups. Keep the actual visibility,
    # ramp, contour weighting and steel/fire responses of the connected output.
    code = prop(core, 'code')
    taps = code[code.index('// SH05 taps'):code.index('// SH05 contour')]
    assert 'uv+off*px' in taps and 'uv+2*off*px' in taps and 'otherZ-depth' in taps
    body = code[:code.index(' if (!duel) {')] + '\n}\n'
    body += code[code.index('// SH05 display'):code.index('// SH05 taps')]
    body += code[code.index('// SH05 contour'):]
    prefix = """
float3 Frame=float3(.32,.36,.39);
float3 KeyDir=float3(0,0,1), NWorld=KeyDir;
float ZScene=700, Grade=Scene.x, Ink=Scene.y, Night=Scene.z, Dusk=TimeOfDay;
float Haze=0, Feather=.17-.06*Night, Bands=.63+.16*Night, KeyThreshold=.11-.23*Night;
float DuelMask=0,ZHero=0,nearId=0,farId=0,nearCorner=0,farCorner=0,gap=0,Windup=0,Flaming=0;
"""
    prefix += 'int col=int(UV.x*%d);\n' % (2*len(cases))
    prefix += 'if(col>=%d){col-=%d;Frame*=.06;}\n' % (len(cases),len(cases))
    for i, (_, tag, z, near, far, gap, tell, fire) in enumerate(cases):
        prefix += (f'if(col=={i}){{DuelMask={tag};ZHero={z};nearId={near};farId={far};'
                   f'gap={gap};Windup={tell};Flaming={fire};}}\n')
    probe = u.new_object(u.Material)
    probe.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)

    def node(cls, **kw):
        n = ml.create_material_expression(probe, cls)
        n.set_editor_properties(kw)
        return n

    args = {k: node(u.MaterialExpressionCollectionParameter, collection=prop(pins[k], 'collection'),
                    parameter_name=k) for k in (*controls, 'RampPhase')}
    args.update(UV=node(u.MaterialExpressionTextureCoordinate),
                Scene=node(u.MaterialExpressionVectorParameter, parameter_name='Scene'),
                TimeOfDay=node(u.MaterialExpressionScalarParameter, parameter_name='TimeOfDay'),
                CelRamp=node(u.MaterialExpressionTextureObject, texture=prop(pins['CelRamp'], 'texture'),
                             sampler_type=prop(pins['CelRamp'], 'sampler_type')))
    names = []
    for k in args:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', k)
        names.append(pin)
    output = node(u.MaterialExpressionCustom, code=prefix+body, inputs=names,
                  output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    for k, n in args.items():
        assert ml.connect_material_expressions(n, '', output, k)
    assert ml.connect_material_property(output, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(probe)
    return probe


def sample(world, probe, report, row):
    rt = u.RenderingLibrary
    mid = u.MaterialLibrary.create_dynamic_material_instance(world, probe)
    mid.set_vector_parameter_value('Scene', u.LinearColor(*[float(row[k]) for k in ('grade','ink','night')], 1))
    mid.set_scalar_parameter_value('TimeOfDay', float(row['stage'] != 'morning'))
    target = rt.create_render_target2d(world, 2*len(cases), 1, u.TextureRenderTargetFormat.RTF_RGBA32F)
    try:
        rt.draw_material_to_render_target(world, target, mid)
        pixels = rt.read_render_target_raw(world, target, False)
    finally:
        rt.release_render_target2d(target)
    assert len(pixels) == 2*len(cases)
    values = {case[0]: [p.r, p.g, p.b] for case, p in zip(cases, pixels)}
    report['samples'].append(dict(stage=row['stage'], rgb=values))
    assert all(math.isfinite(x) for rgb in values.values() for x in rgb)
    for a, b in [('meadow','foreign'), ('meadow','hidden'), ('id','both'),
                 ('hero','heroTell'), ('heroSword','heroFire')]:
        assert math.dist(values[a], values[b]) < .001, (a,b,values)
    for a, b in [('meadow','hero'), ('knight','depth'), ('knight','id'), ('second','warning'),
                 ('steel','tip'), ('tip','litTip'), ('heroSword','tip')]:
        assert math.dist(values[a], values[b]) > .01, (a,b,values)
    assert math.dist(values['knight'], values['second']) < math.dist(values['knight'], values['id'])
    assert values['fire'][0] > values['steel'][0] and values['fire'][2] < values['steel'][2]
    assert values['litTip'][0] > values['litTip'][1] > values['litTip'][2]
    return {case[0]: [p.r, p.g, p.b] for case, p in zip(cases, pixels[len(cases):])}
