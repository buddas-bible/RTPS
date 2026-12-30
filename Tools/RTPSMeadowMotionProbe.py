"""SH06. Measure contour coverage by direction, then replay projected swing angles."""
import math
import unreal as u
from RTPSMeadowLightingProbe import ml, prop

# Straight stencil boundary, sampled every 1/256 texel along its inward normal.
# Radius two reaches sqrt(8) at the corners. Integrate to three texels.
SAMPLES = 3*256
ANGLES = 91
PROFILES = ('player', 'knight', 'warning')


def build():
    mat = u.load_asset('/Game/Art/Meadow/M_PP_Meadow')
    core = ml.get_material_property_input_node(mat, u.MaterialProperty.MP_EMISSIVE_COLOR)
    code = prop(core, 'code')
    kernel = code[code.index('float nearId='):code.index('if (blade)')]
    # Keep the output's actual tap vectors, loop and reduction. Substitute
    # analytic stencil fetches only. Flat depth isolates the ID contribution.
    for offset in ('off', 'diag', '2*off', '2*diag'):
        fetch = f'SceneTextureLookup(ClampSceneTextureUV(uv+{offset}*px,25),25,false).r'
        assert kernel.count(fetch) == 1, offset
        kernel = kernel.replace(fetch, f'(dot({offset},axis)>inset ? 0.0 : id)')
    kernel = kernel.replace('SceneTextureLookup(ClampSceneTextureUV(sceneUV+off*texel,1),1,false).r', 'depth')
    assert 'SceneTextureLookup' not in kernel
    prefix = """
int row = int(UV.y * %d);
int mode = row / %d;
float angle = radians(float(row %% %d));
float2 axis = float2(cos(angle),sin(angle));
float inset = UV.x * 3.0;
float depth=700, Ink=.3;
bool boss=mode!=0;
float id=boss?214:211;
float tell=mode==2?1:0;
""" % (ANGLES*len(PROFILES), ANGLES, ANGLES)
    suffix = """
float baseline = max(saturate(nearId),saturate(farId)*(boss ? lerp(.35,1.0,tell) : 0));
return float3(edge,baseline,1);
"""
    probe = u.new_object(u.Material)
    probe.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    uv = ml.create_material_expression(probe, u.MaterialExpressionTextureCoordinate)
    pin = u.CustomInput()
    pin.set_editor_property('input_name', 'UV')
    node = ml.create_material_expression(probe, u.MaterialExpressionCustom)
    node.set_editor_properties(dict(code=prefix+kernel+suffix, inputs=[pin],
                                    output_type=u.CustomMaterialOutputType.CMOT_FLOAT3))
    assert ml.connect_material_expressions(uv, '', node, 'UV')
    assert ml.connect_material_property(node, '', u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(probe)
    return probe


def widths(world, probe, report):
    rt = u.RenderingLibrary
    h = ANGLES * len(PROFILES)
    target = rt.create_render_target2d(world, SAMPLES, h, u.TextureRenderTargetFormat.RTF_RGBA32F)
    try:
        rt.draw_material_to_render_target(world, target, probe)
        pixels = rt.read_render_target_raw(world, target, False)
    finally:
        rt.release_render_target2d(target)
    assert len(pixels) == SAMPLES*h and all(p.b > .999 for p in pixels)
    report.update(method='Analytic stencil, GPU integrated inner coverage in stencil texels; projected PIE angles',
                  samplesPerTexel=SAMPLES//3, angles=ANGLES, profiles={})
    for index, name in enumerate(PROFILES):
        current, original = [], []
        for angle in range(ANGLES):
            start = (index*ANGLES+angle)*SAMPLES
            strip = pixels[start:start+SAMPLES]
            current.append(sum(p.r for p in strip)*3/SAMPLES)
            original.append(sum(p.g for p in strip)*3/SAMPLES)
        nominal = (1.,1.35,2.)[index]
        previous = max(abs(x/nominal-1) for x in original)
        error = max(abs(x/nominal-1) for x in current)
        report['profiles'][name] = dict(axial=current[0], diagonal=current[45], oldDiagonal=original[45],
                                         minimum=min(current), maximum=max(current),
                                         maxRelativeError=error, oldMaxRelativeError=previous)
        assert all(math.isfinite(x) for x in current+original)
        assert abs(current[0]-nominal)<.005 and abs(current[45]-nominal)<.02
        assert .27 < previous < .31 and error < .04, report['profiles'][name]
    return current, original  # Warning poses use the two-texel profile.


def check_motion(poses, table, dark, report):
    current, original = table
    report['motion'] = []
    for stage in ('morning','sunset','moon_only','mass_fire'):
        rows = [r for r in poses if r['stage'] == stage]
        assert [int(r['frame']) for r in rows] == list(range(20,51)), stage
        tips, angles = [], []
        for r in rows:
            x, y = float(r['tipX']), float(r['tipY'])
            dx, dy = x-float(r['guardX']), y-float(r['guardY'])
            assert math.hypot(dx,dy)>1
            tips.append((x,y))
            angles.append(round(math.degrees(math.atan2(abs(dx),abs(dy)))))
        def variation(values):
            samples = [values[i] for i in angles]
            changes = [abs(a-b) for a,b in zip(samples, samples[1:])]
            return max(samples)-min(samples), sum(changes)/len(changes), max(changes)
        travel = max(math.dist(tips[0],p) for p in tips)
        span, mean, peak = variation(current)
        prior, old_mean, old_peak = variation(original)
        report['motion'].append(dict(stage=stage, frames=len(rows), tipTravelPx=travel,
                                     minAngle=min(angles), maxAngle=max(angles),
                                     oldWidthSpan=prior, widthSpan=span,
                                     oldMeanFrameChange=old_mean, meanFrameChange=mean,
                                     oldPeakFrameChange=old_peak, peakFrameChange=peak))
        assert travel>4 and len(set(angles))>=3 and span<prior, report['motion'][-1]
        assert mean<old_mean and peak<=old_peak, report['motion'][-1]

    # Display-referred luma on a deliberately dark input. These are not nits.
    def luma(rgb):
        return sum(v*w for v,w in zip(rgb,(.2126,.7152,.0722)))
    report['night'] = []
    for stage, key in (('moon_only','tip'),('mass_fire','litTip')):
        values = dark[stage]
        rgb = values[key]
        bg, tip = luma(values['meadow']), luma(rgb)
        report['night'].append(dict(stage=stage, tipRGB=rgb, tipLuma=tip, groundLuma=bg,
                                    lumaDifference=tip-bg))
        assert tip-bg>.55 and math.dist(values['hidden'],values['meadow'])<.001
        assert math.dist(values['heroSword'],values['heroFire'])<.001
        if stage=='moon_only':
            assert rgb[2]>rgb[0] and tip>.90
        else:
            assert rgb[0]>rgb[1]>rgb[2] and rgb[1]-rgb[2]>.45
    report['result']='PASS'
