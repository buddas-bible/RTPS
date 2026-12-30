"""SH03. Offscreen numeric tests for the world normal and transmission in M_Grass3."""
import math
import unreal as u
from RTPSMeadowProbe import nearest_blade
from RTPSMeadowLightingProbe import prop, sources

ml, rt = u.MaterialEditingLibrary, u.RenderingLibrary


def custom_mat(code, vectors, scalars, field=None):
    mat = u.new_object(u.Material)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)

    def node(cls, **kw):
        n = ml.create_material_expression(mat, cls)
        n.set_editor_properties(kw)
        return n

    pins = {k: node(u.MaterialExpressionVectorParameter, parameter_name=k) for k in vectors}
    pins.update({k: node(u.MaterialExpressionScalarParameter, parameter_name=k) for k in scalars})
    pins['Coords'] = ml.create_material_expression(mat, u.MaterialExpressionTextureCoordinate)
    if field:
        pins['Field'] = node(u.MaterialExpressionTextureObjectParameter, parameter_name='Field', texture=field)
    args = []
    for name in pins:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', name)
        args.append(pin)
    expr = node(u.MaterialExpressionCustom, inputs=args, code=code, output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    for name, source in pins.items():
        assert ml.connect_material_expressions(source, '', expr, name), name
    assert ml.connect_material_property(expr, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(mat)
    return mat


def build(report):
    grass = u.load_asset('/Game/Materials/M_Grass3')
    output = lambda name: ml.get_material_property_input_node(grass, getattr(u.MaterialProperty, 'MP_'+name))
    n, light, guard = output('NORMAL'), output('EMISSIVE_COLOR'), output('WORLD_POSITION_OFFSET')
    normal = sources(grass, n)
    fill = sources(grass, light)
    assert prop(grass, 'two_sided') and not prop(grass, 'tangent_space_normal')
    assert prop(normal['PositionWS'], 'world_position_shader_offset') == u.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE
    assert isinstance(normal['ToEye'], u.MaterialExpressionCameraVectorWS)
    assert fill['BladeN'] == n and fill['ToEye'] == normal['ToEye']
    assert str(prop(normal['Strength'], 'parameter_name')) == 'Meadow Soft Normals'
    assert str(prop(fill['Transmission'], 'parameter_name')) == 'Meadow Transmission'
    assert isinstance(fill['Burnt'], u.MaterialExpressionVertexInterpolator)
    assert str(prop(fill['MeadowKey'], 'parameter_name')) == 'Meadow Leaf Key'
    assert str(prop(fill['RampPhase'], 'parameter_name')) == 'Meadow Leaf Phase'
    bend = sources(grass, guard)['Offset']
    bend_pins = sources(grass, bend)
    wind = bend_pins['Offset']
    wind_pins = sources(grass, wind)
    assert bend_pins['BladeT'] == wind_pins['BladeT']
    # Both curve paths must normalize in mesh space. The instance transform supplies scale.
    def inputs(node):
        return ml.get_inputs_for_material_expression(grass, node)

    numerator = wind_pins['LengthNumerator']
    assert isinstance(numerator, u.MaterialExpressionOneMinus), 'Extra scale in wind length'
    normalization = inputs(wind_pins['ExistingScaledCurve'])[0]
    divide, fade = inputs(normalization)
    assert fade == numerator, 'Wind and visible curve use different length factors'
    length = inputs(divide)[1]
    length_code = prop(length, 'code')
    assert '2.0 * polygon' in length_code
    nodes = ml.get_material_expressions(grass)
    paths = [node for node in nodes if isinstance(node, u.MaterialExpressionDivide)
             and isinstance(inputs(node)[1], u.MaterialExpressionCustom)
             and prop(inputs(node)[1], 'code') == length_code]
    factors = [inputs(node)[1] for node in nodes if isinstance(node, u.MaterialExpressionMultiply)
               and inputs(node)[0] in paths]
    assert len(paths) == len(factors) == 2 and all(isinstance(f, u.MaterialExpressionOneMinus)
                                                  for f in factors), 'Check rest and visible blade lengths'
    report.update(meshSpaceLengthPaths=len(paths))
    assert str(prop(bend_pins['Field'], 'parameter_name')) == 'MeadowBend'
    curve = next(a for a in ml.get_material_expressions(grass) if isinstance(a, u.MaterialExpressionCustom)
                 and prop(a, 'description') == 'Bezier' and 't' in sources(grass, a))
    report.update(material=grass.get_path_name(), space='world', position='camera relative including WPO',
                  expressions=[x.get_name() for x in (curve, wind, bend, guard, n, light)], lighting=[], cases=[])
    # Three corners of a controlled strip triangle. Reuse the material's own
    # equations with explicit wind, clipping and pressure instead of time-varying noise.
    vertex = """
struct BladeTest {
 float2 curve(float2 P0,float2 P1,float2 P2,float t) { %s }
 float3 wind(float3 ExistingWorldOffset,float3 WorldHeading,float3 LocalXAxisWorld,float3 LocalZAxisWorld,
             float2 P0,float2 RestP1,float2 RestP2,float BladeT,float2 ExistingScaledCurve,
             float LengthNumerator,float WindStrength,float Units) { %s }
 float3 bend(float3 Offset,float3 RootWS,float3 VertexWS,float BladeT,Texture2D Field,
             SamplerState FieldSampler,float InvExtent) { %s }
 float3 collapse(float Value,float3 RootWS,float3 VertexWS,float3 Offset) { %s }
};
BladeTest blade;
float corner = floor(Coords.x*4.0);
float t0 = min(Cut,.5);
float t = corner==1 ? min(Cut,.625) : t0;
float2 a = float2(0,0), b = Shape.xy, c = float2(Shape.z,0);
float scale = 3.0 / (distance(a,c)+2*(distance(a,b)+distance(b,c)));
float2 p = blade.curve(a,b,c,t)*scale + float2(Force*t*t,0);
float3 vertex = XAxis*100*t + YAxis*(corner==2 ? 2.0 : 0.0);
float3 offset = XAxis*(p.x-t)*100 + ZAxis*p.y*100;
offset = blade.wind(offset,Heading,XAxis,ZAxis,a,b,c,t,p,1,Force,100);
float3 root = float3(0,0,0);
offset = blade.bend(offset,root,vertex,t,Field,FieldSampler,.00005);
return .5 + (vertex + blade.collapse(State,root,vertex,offset))/512;
""" % tuple(prop(x, 'code') for x in (curve, wind, bend, guard))
    shape = custom_mat(vertex, ['Shape','XAxis','YAxis','ZAxis','Heading'], ['Force','Cut','State'],
                       field=prop(bend_pins['Field'], 'texture'))
    # Affine UV interpolation over the triangle drives actual hardware ddx/ddy.
    normal_code = """
struct LeafTest {
 float3 surface(float3 PositionWS,float3 ToEye,float Strength,float DistanceBlend) { %s }
};
LeafTest leaf;
return .5+.5*leaf.surface(Along*Coords.x+Across*Coords.y,ToEye,Strength,DistanceBlend);
""" % prop(n, 'code')
    surface = custom_mat(normal_code, ['Along','Across','ToEye'], ['Strength','DistanceBlend'])
    transmission = custom_mat(prop(light, 'code'), ['BladeN','ToEye','SunDir','Leaf','Existing','MeadowKey'],
                              ['BladeT','Transmission','Burnt','DebugView','Fill','RampPhase'])
    return shape, surface, transmission


def unit(v):
    length = math.hypot(*v)
    assert length > 1e-6, v
    return tuple(x/length for x in v)


def subtract(a, b):
    return tuple(x-y for x, y in zip(a,b))


def angle(a, b):
    return math.degrees(math.acos(max(-1, min(1, sum(x*y for x,y in zip(unit(a), unit(b)))))))


def set_params(mid, **kw):
    for name, value in kw.items():
        if isinstance(value, (list,tuple)):
            mid.set_vector_parameter_value(name, u.LinearColor(*value, 1))
        else:
            mid.set_scalar_parameter_value(name, value)


def pixel(world, target, x=1):
    p = rt.read_render_target_raw_pixel(world, target, x, 1)
    assert all(math.isfinite(a) for a in (p.r,p.g,p.b))
    return (p.r,p.g,p.b)


def sample_shape(world, probes, report, location):
    comp, idx, tr = nearest_blade(world, location)
    live = comp.get_material(0)
    param = live.get_scalar_parameter_value
    assert live.get_texture_parameter_value('MeadowBend') and param('MeadowInverseExtent') > 0
    stride = prop(comp, 'num_custom_data_floats')
    data = prop(comp, 'per_instance_sm_custom_data')

    def blade_param(k, slot):
        lo, hi = param(k+' Min'), param(k+' Max')
        return lo+(hi-lo)*data[idx*stride+slot]

    def axis(i):
        q = tr.transform_location(u.Vector(*(float(j==i) for j in range(3)))) - tr.translation
        return (q.x,q.y,q.z)

    shape, surface = [u.MaterialLibrary.create_dynamic_material_instance(world, mat) for mat in probes[:2]]
    controls = [blade_param('Mid Point',0), blade_param('Curve',1), param('Grass Height')]
    report['instance'] = dict(component=comp.get_name(), index=idx, stride=stride, controls=controls,
                              softness=param('Meadow Soft Normals'), transmission=param('Meadow Transmission'))
    set_params(shape, Shape=controls, XAxis=axis(0), YAxis=axis(1), ZAxis=axis(2))
    target = rt.create_render_target2d(world,4,4,u.TextureRenderTargetFormat.RTF_RGBA32F)
    field = rt.create_render_target2d(world,4,4,u.TextureRenderTargetFormat.RTF_RGBA16F)
    shape.set_texture_parameter_value('Field', field)

    def measure(eye, strength, fade=0):
        set_params(surface,ToEye=eye,Strength=strength,DistanceBlend=fade)
        rt.draw_material_to_render_target(world,target,surface)
        vec = [2*x-1 for x in pixel(world,target)]
        assert abs(math.hypot(*vec)-1) < .002, vec
        return vec

    def triangle(label, heading=(0,0,0), pressure=False, cut=1, state=0):
        set_params(shape, Heading=heading, Force=.23 if any(heading) else 0, Cut=cut, State=state)
        rt.clear_render_target2d(world,field,u.LinearColor(1,.5,1,1) if pressure else u.LinearColor(0,0,0,0))
        rt.draw_material_to_render_target(world,target,shape)
        a,b,c = [[(x-.5)*512 for x in pixel(world,target,i)] for i in range(3)]
        v,w = subtract(b,a),subtract(c,a)
        set_params(surface,Along=v,Across=w)
        row = dict(case=label, length=math.hypot(*v), width=math.hypot(*w))
        report['cases'].append(row)
        if row['length'] < .001:
            row['fallback'] = measure((0,0,1),0)
            assert math.dist(row['fallback'],(0,0,1)) < .001
            return None
        ref = unit((v[1]*w[2]-v[2]*w[1],v[2]*w[0]-v[0]*w[2],v[0]*w[1]-v[1]*w[0]))
        if ref[2]<0:
            ref = tuple(-x for x in ref)
        opposite = tuple(-x for x in ref)
        raw = measure(ref,0)
        row.update(geometric=ref, raw=raw, errorDeg=angle(ref,raw),
                   reverseErrorDeg=angle(opposite,measure(opposite,0)),
                   softErrorDeg=angle(ref,measure(ref,param('Meadow Soft Normals'))))
        assert max(row['errorDeg'],row['reverseErrorDeg']) < .1 and row['softErrorDeg'] < 8, row
        if label=='still':
            row['far'] = measure(ref,param('Meadow Soft Normals'),1)
            assert row['far'][2] >= raw[2]-.001
        return raw

    try:
        base = triangle('still')
        x = triangle('windX',(1,0,0))
        y = triangle('windY',(0,1,0))
        bent = triangle('pressure',pressure=True)
        restored = triangle('restored')
        triangle('cutEdge',cut=.56)
        assert triangle('cutCollapsed',cut=.35) is None and triangle('consumed',state=1) is None
        char = triangle('scorched',state=.5)
        report.update(windChangeDeg=angle(x,y), bendChangeDeg=angle(base,bent),
                      recoveryError=math.dist(base,restored), scorchError=math.dist(base,char))
        assert report['windChangeDeg'] > .1 and report['bendChangeDeg'] > .1
        assert report['recoveryError'] < .001 and report['scorchError'] < .001
    finally:
        rt.release_render_target2d(field)
        rt.release_render_target2d(target)

def sample_light(world, probes, report, stage, location):
    comp, _, _ = nearest_blade(world,location)
    live = comp.get_material(0)
    mpc = u.load_asset('/Game/Materials/MPC_MeadowLighting')
    vec = lambda c: (c.r,c.g,c.b)
    key = vec(live.get_vector_parameter_value('Meadow Leaf Key'))
    phase = live.get_scalar_parameter_value('Meadow Leaf Phase')
    sun = vec(u.MaterialLibrary.get_vector_parameter_value(world,mpc,'SunDir'))
    expected = vec(u.MaterialLibrary.get_vector_parameter_value(world,mpc,'KeyDir'))
    assert math.dist(key,expected)<.0001 and phase==u.MaterialLibrary.get_scalar_parameter_value(world,mpc,'RampPhase')
    assert phase==dict(morning=0,sunset=1,moon_only=2,mass_fire=2)[stage]
    mid = u.MaterialLibrary.create_dynamic_material_instance(world,probes[2])
    target = rt.create_render_target2d(world,4,4,u.TextureRenderTargetFormat.RTF_RGBA32F)
    toward = tuple(-x for x in key)
    strength = live.get_scalar_parameter_value('Meadow Transmission')
    set_params(mid, MeadowKey=key, RampPhase=phase, SunDir=sun, Leaf=(.14,.32,.09), Existing=(0,0,0),
               Fill=live.get_scalar_parameter_value('Meadow Bounce'))

    def evaluate(eye, t=1, burnt=0, debug=0, power=strength):
        set_params(mid,BladeN=eye, ToEye=eye, BladeT=t, Burnt=burnt, DebugView=debug, Transmission=power)
        rt.draw_material_to_render_target(world,target,mid)
        return pixel(world,target)

    try:
        base = evaluate(toward,power=0)
        tip = evaluate(toward)
        delta = subtract(tip, base)
        row = dict(stage=stage, phase=phase, key=key, backlight=tip, additionalRGB=delta,
                   front=evaluate(key), root=evaluate(toward,0), scorched=evaluate(toward,burnt=1),
                   debug=evaluate(toward,debug=1), disabled=base)
        report['lighting'].append(row)
        assert min(delta)>0 and math.dist(row['front'],base)<.0001 and math.dist(row['root'],base)<.0001, row
        assert max(row['scorched']+row['debug'])<.0001, row
        assert math.dist(evaluate(toward,power=strength*.5),[(a+b)/2 for a,b in zip(tip,base)])<.0001
    finally:
        rt.release_render_target2d(target)


def finish(report):
    light = report['lighting']
    assert [x['stage'] for x in light]==['morning','sunset','moon_only','mass_fire']
    morning, sunset, night, fire = [x['additionalRGB'] for x in light]
    assert sunset[0] > morning[0] > night[0] and night[2] > night[0]
    assert math.dist(night,fire)<.0001
    report['result']='PASS'
