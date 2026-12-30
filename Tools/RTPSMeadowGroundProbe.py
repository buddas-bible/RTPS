"""SH04. Exercise the connected ground and leaf code using PIE's shared type and fire maps."""
import math
import unreal as u
from RTPSMeadowLightingProbe import prop, sources
from RTPSMeadowProbe import nearest_blade

ml, rt = u.MaterialEditingLibrary, u.RenderingLibrary


def build(report):
    soil = u.load_asset('/Game/Materials/Marching_Cube/M_Grass')
    grass = u.load_asset('/Game/Materials/M_Grass3')
    meadow = u.load_asset('/Game/Art/Meadow/M_PP_Meadow')
    ink = u.load_asset('/Game/BossEncounter/Direction/M_PP_DuelInk')
    get = ml.get_material_property_input_node
    inputs = ml.get_inputs_for_material_expression
    ground = get(soil, u.MaterialProperty.MP_BASE_COLOR)
    relief = get(soil, u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    cover = sources(soil, ground)['Cover']
    maps = sources(soil, cover)
    axis = sources(soil, relief)
    assert maps['PositionWS'] == sources(soil, ground)['PositionWS']
    assert prop(maps['PositionWS'], 'world_position_shader_offset') == u.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS
    assert str(prop(maps['Dry'], 'parameter_name')) == 'Grass_Dry'
    assert str(prop(maps['Green'], 'parameter_name')) == 'Grass_Normal'
    assert str(prop(axis['AmountCm'], 'parameter_name')) == 'Meadow Ground Height Cm'
    assert prop(axis['AmountCm'], 'default_value') == 0
    # Walk the same leaf branches used by the live light fill, char and collapse.
    fill = get(grass, u.MaterialProperty.MP_EMISSIVE_COLOR)
    pins = sources(grass, fill)
    leaf, tint = inputs(grass, pins['Leaf'])
    tint_pins = sources(grass, tint)
    legacy = tint_pins['Legacy']
    kind = inputs(grass, tint_pins['TypeCode'])[0]
    guard = get(grass, u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    fire = sources(grass, guard)['Value']
    scorch = inputs(grass, pins['Burnt'])[0]
    assert sources(grass, scorch)['Value'] == fire
    char, = [n for n in ml.get_material_expressions(grass)
             if isinstance(n, u.MaterialExpressionLinearInterpolate)
             and inputs(grass, n)[0] == pins['Leaf'] and inputs(grass, n)[2] == pins['Burnt']]
    black = prop(inputs(grass, char)[1], 'constant')
    for ground_map, leaf_map in ((maps['TypeTex'], sources(grass, kind)['TypeTex']),
                                 (maps['FireTex'], sources(grass, fire)['StateTex'])):
        assert prop(ground_map, 'parameter_name') == prop(leaf_map, 'parameter_name')
    assert prop(maps['Wet'], 'collection') == prop(tint_pins['Wet'], 'collection')
    assert sources(grass, kind)['Wet'] == tint_pins['Wet']
    assert sources(grass, kind)['MeadowPhase'] == pins['RampPhase']
    assert str(prop(maps['Wet'], 'parameter_name')) == 'Moisture'
    assert prop(leaf, 'code').split('float h =')[0].strip() in prop(ground, 'code')
    grade_code = prop(get(meadow, u.MaterialProperty.MP_EMISSIVE_COLOR), 'code')
    ink_code = prop(get(ink, u.MaterialProperty.MP_EMISSIVE_COLOR), 'code')
    # Both passes grade untagged terrain before the character/stencil branches.
    grade = grade_code[:grade_code.index('float deltaZ')] + '\nreturn color;'
    terrain = ink_code[:ink_code.index('float id =')] + '\nreturn terrain;'
    report.update(method='GPU material functions, fixed detail/albedo input and display transfer, untagged PP at 7m',
                  displacement=prop(axis['HeightSample'], 'texture').get_path_name())
    code = """
struct MeadowTest {
 float3 cover(float3 PositionWS,Texture2D TypeTex,Texture2D FireTex,float Wet,float Dry,float Green){ %s }
 float3 soil(float3 SourceRGB,float3 PositionWS,float Strength,float3 Cover){ %s }
 float3 blade(float3 SourceRGB,float T,float3 PositionWS,float Strength){ %s }
 float kind(float3 RootWS,Texture2D TypeTex,float Wet,float MeadowPhase){ %s }
 float fire(float3 RootWS,Texture2D StateTex,float Size){ %s }
 float3 legacy(float Moisture,float3 DryTint){ %s }
 float3 tint(float3 Legacy,float TypeCode,float3 NormalTint,float3 DryTint,float Wet){ %s }
 float charred(float Fallback,float Value){ %s }
 float3 collapse(float Value,float3 RootWS,float3 VertexWS,float3 Offset){ %s }
 float3 offset(float3 HeightSample,float AmountCm){ %s }
 float3 grade(float3 Frame,float ZScene,float Grade,float Haze){ %s }
 float3 ink(float3 Frame,float Depth,float Dusk,float Night){ %s }
};
MeadowTest f;
float3 loc=Point.xyz;
float3 cover=f.cover(loc,Types,States,Wet,Paint.x,Paint.y);
float kind=f.kind(loc,Types,Wet,Phase);
float state=f.fire(loc,States,2048);
float3 tint=f.tint(f.legacy(Wet,LegacyDry),kind,NormalHue,DryHue,Wet);
float3 blade=f.blade(float3(.05,.16,.04),.55,loc,1)*tint;
blade=lerp(blade,BlackHue,f.charred(0,state));
float3 soil=f.soil(float3(.18,.18,.18),loc,1,cover);
float3 v=loc+float3(0,0,1);
float visible=1+f.collapse(state,loc,v,float3(0,0,0)).z;
int column=int(floor(UV.x*9));
if(column==0) return cover;
if(column==1) return float3(kind,state,visible);
if(column==2) return pow(saturate(blade),1/2.2);
if(column==3) return pow(saturate(soil),1/2.2);
if(column==4 || column==5){
 float3 src=pow(saturate(column==4?blade:soil),1/2.2);
 return f.ink(f.grade(src,700,Lighting.x,0),700,Lighting.y,Lighting.z);
}
if(column==8) return float3(f.kind(loc,Types,Wet,-1),Wet,Phase);
float3 d=f.offset(HeightRGB,column==6 ? 0:1);
return .5+.5*d;
""" % tuple([prop(n,'code') for n in (cover,ground,leaf,kind,fire,legacy,tint,scorch,guard,relief)] + [grade,terrain])
    mat = u.new_object(u.Material)
    mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)

    def node(cls, **kw):
        n = ml.create_material_expression(mat, cls)
        n.set_editor_properties(kw)
        return n

    def texture(k, src):
        return node(u.MaterialExpressionTextureObjectParameter, parameter_name=k, texture=prop(src,'texture'),
                    sampler_type=prop(src,'sampler_type'))

    def collection(src):
        return node(u.MaterialExpressionCollectionParameter, collection=prop(src,'collection'),
                    parameter_name=prop(src,'parameter_name'))

    links = {k:node(u.MaterialExpressionVectorParameter, parameter_name=k) for k in ('Point','Paint','Lighting')}
    links.update(Types=texture('TypeProbe',maps['TypeTex']), States=texture('StateProbe',maps['FireTex']),
                 Wet=collection(maps['Wet']), LegacyDry=collection(sources(grass,legacy)['DryTint']),
                 BlackHue=node(u.MaterialExpressionConstant3Vector, constant=black),
                 NormalHue=node(u.MaterialExpressionConstant3Vector, constant=prop(tint_pins['NormalTint'],'default_value')),
                 DryHue=node(u.MaterialExpressionConstant3Vector, constant=prop(tint_pins['DryTint'],'default_value')),
                 Phase=node(u.MaterialExpressionScalarParameter, parameter_name='Phase'),
                 UV=node(u.MaterialExpressionTextureCoordinate))
    height = node(u.MaterialExpressionTextureSample, texture=prop(axis['HeightSample'],'texture'),
                  sampler_type=prop(axis['HeightSample'],'sampler_type'))
    assert ml.connect_material_expressions(node(u.MaterialExpressionConstant2Vector, r=.37, g=.58),'',height,'UVs')
    links['HeightRGB'] = height
    args = []
    for k in links:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', k)
        args.append(pin)
    shader = node(u.MaterialExpressionCustom, code=code,inputs=args,output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    for k,source in links.items():
        assert ml.connect_material_expressions(source,'',shader,k), k
    assert ml.connect_material_property(shader,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(mat)
    return mat

def bindings(world, report):
    textures = set()
    phases = set()
    leaves = 0
    for c in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if c.get_world()!=world or not c.get_instance_count():
            continue
        mesh = prop(c, 'static_mesh')
        if not mesh or mesh.get_name()!='SM_Grass':
            continue
        m = c.get_material(0)
        phases.add(m.get_scalar_parameter_value('Meadow Leaf Phase'))
        textures.add((m.get_texture_parameter_value('GrassTypeMap'), m.get_texture_parameter_value('GrassFireState')))
        leaves += 1
    assert len(textures)==1 and leaves, (leaves, textures)
    assert len(phases)==1 and min(phases)>=0, phases
    pair = textures.pop()
    assert all(pair)
    count = 0
    for c in u.ObjectIterator(u.LandscapeComponent):
        if c.get_world() != world:
            continue
        m = c.get_material_instance_dynamic(0)
        assert m and tuple(m.get_texture_parameter_value(k) for k in ('GrassTypeMap','GrassFireState')) == pair, c.get_path_name()
        count += 1
    assert count>0
    report.update(landscapeComponents=count, grassComponents=leaves, sharedTextures=True)
    return pair, next(iter(phases))


def sample(world, probe, report, name, pos, row):
    grid = next(g for g in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if g.get_outer()==world)
    cell = grid.get_grass_map_sample(pos)
    material = u.MaterialLibrary.create_dynamic_material_instance(world,probe)
    textures,phase = bindings(world,report)
    material.set_scalar_parameter_value('Phase',phase)
    for param, tex in zip(('TypeProbe','StateProbe'),textures):
        material.set_texture_parameter_value(param,tex)
    weights = [cell.landscape_dry_weight,cell.landscape_normal_weight]
    xy = [pos.x,pos.y]
    material.set_vector_parameter_value('Point',u.LinearColor(*xy,0,1))
    material.set_vector_parameter_value('Paint',u.LinearColor(*weights,0,1))
    material.set_vector_parameter_value('Lighting',u.LinearColor(float(row['grade']),float(row['stage']!='morning'),float(row['night']),1))
    target = rt.create_render_target2d(world,9,1,u.TextureRenderTargetFormat.RTF_RGBA32F)
    try:
        rt.draw_material_to_render_target(world,target,material)
        colors = [[c.r,c.g,c.b] for c in rt.read_render_target_raw(world,target,False)]
    finally:
        rt.release_render_target2d(target)
    assert len(colors)==9 and all(math.isfinite(x) for c in colors for x in c)
    cover,meta,blade,soil,blade_pp,soil_pp,off,on,control = colors
    assert max(abs(v-.5) for v in off) < .001 and max(abs(v-.5) for v in on[:2]) < .001, colors
    assert .001 < abs(on[2]-.5) <= .5, on
    report['groundWPO'] = dict(disabledCm=[2*x-1 for x in off], oneCmControl=[2*x-1 for x in on])
    obs = dict(name=name,stage=row['stage'],xy=xy,source=cell.source.name,kind=cell.type.name,
               paintDryNormal=weights,cover=cover,typeByte=round(meta[0]*255),stateByte=round(meta[1]*255),
               noDirectorByte=round(control[0]*255),moisture=control[1],phase=control[2],
               visible=meta[2]>.5,soilBefore=soil,soilAfter=soil_pp,
               bladeBefore=blade if meta[2]>.5 else None,bladeAfter=blade_pp if meta[2]>.5 else None)
    report['samples'].append(obs)
    if cell.source.name.upper() in ('PCG','LANDSCAPE') and cell.type.name.upper() in ('NORMAL','DRY'):
        assert obs['typeByte']==(170 if cell.type.name.upper()=='DRY' else 85), obs
    if abs(pos.x%100-50)<.01 and abs(pos.y%100-50)<.01 and obs['typeByte'] in (85,170):
        assert abs(cover[0]-(obs['typeByte']==170))<.005, obs
    for a,b in ((soil,soil_pp),(blade,blade_pp)):
        assert max(a)>0 and max(b)>0 and math.dist(a,b)>.001,obs
    return obs


def compare(normal,dry):
    assert normal['typeByte']==85 and dry['typeByte']==170
    for key in ('soilBefore','soilAfter','bladeBefore','bladeAfter'):
        # The change from green to straw must survive both grades.
        green,straw = normal[key],dry[key]
        assert (green[1]-green[0]) - (straw[1]-straw[0]) > .035, (key,normal,dry)


def palette(world,probe,report,row,points):
    report.setdefault('samples', [])
    a,b = [sample(world,probe,report,name,points[name],row) for name in ('normal','dry')]
    compare(a,b)
    if row['stage'] != 'morning':
        return
    grid = next(g for g in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if g.get_outer()==world)
    # Locate an actual adjacent green/straw pair in the encounter bake.
    for x in range(-4,5):
        for y in range(-10,11):
            p = u.Vector(100*x+50,100*y+50,100)
            if grid.get_grass_map_sample(p).type.name!='NORMAL':
                continue
            for dx,dy in ((1,0),(0,1),(-1,0),(0,-1)):
                if grid.get_grass_map_sample(p+u.Vector(100*dx,100*dy,0)).type.name!='DRY':
                    continue
                band = [sample(world,probe,report,'edge',p+u.Vector(dx*i,dy*i,0),row)
                        for i in (25,42,49,51,58,75)]
                mix = [s['cover'][0] for s in band]
                assert mix[0]<.01 and mix[-1]>.99 and all(a<b for a,b in zip(mix,mix[1:])),mix
                assert math.dist(band[2]['soilAfter'],band[3]['soilAfter'])<.05,band
                report['edgeMix']=mix
                return
    raise AssertionError('No adjacent Landscape types in meadow')


def unpainted_cells(editor):
    # Zero-valued defaults from an out-of-bake CPU query alone are inconclusive.
    # Read the actual Landscape weightmaps in the editor world, without painting.
    proxy = next(obj for obj in u.ObjectIterator(u.LandscapeProxy)
                 if obj.get_world() == editor and obj.get_component_by_class(u.LandscapeComponent))
    actors = u.get_editor_subsystem(u.EditorActorSubsystem)
    data = actors.spawn_actor_from_class(u.RTPSGrassLandscapeData, u.Vector(0,0,0), transient=True)
    try:
        data.set_editor_property('landscape', proxy)
        data.set_editor_property('bake_half_extent', u.Vector2D(16000,16000))
        data.set_editor_property('bake_priority', -10000)
        assert data.bake_landscape_weights() > 0
        return {(xy.x,xy.y) for xy,w in prop(data,'baked_weights').items() if w.normal==w.dry==0}
    finally:
        actors.destroy_actor(data)


def finish(world,probe,report,row,points,unpainted):
    grid = next(g for g in u.ObjectIterator(u.RTPSVegetationGridSubsystem) if g.get_outer()==world)
    for _ in range(900):
        if grid.get_cell_at_location(points['dry']).burnt:
            break
        yield
    yield
    yield
    char = sample(world,probe,report,'scorched',points['normal'],row)
    ash = sample(world,probe,report,'consumed',points['dry'],row)
    assert char['stateByte']==128 and char['visible'] and char['cover'][1:]==[1,0],char
    assert ash['stateByte']==255 and not ash['visible'] and ash['cover'][1:]==[1,1],ash
    assert grid.get_cell_at_location(points['normal']).instance_count>0
    assert grid.get_cell_at_location(points['dry']).burnt
    live = [s for s in report['samples'] if s['stage']=='moon_only']
    assert len(live)==2
    for before,after in zip(live,(char,ash)):
        assert sum(before['soilBefore'])>sum(after['soilBefore']),after
        assert sum(before['soilAfter'])>sum(after['soilAfter']),after
    assert sum(char['bladeAfter']) < sum(live[0]['bladeAfter'])
    # Find a real unpainted cell with roots, independent of loaded proxy order.
    candidates = []
    for comp in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if comp.get_world()!=world or not comp.get_instance_count() or not prop(comp,'static_mesh'):
            continue
        if prop(comp,'static_mesh').get_name()!='SM_Grass':
            continue
        for i in (0,comp.get_instance_count()//2,comp.get_instance_count()-1):
            xyz = comp.get_instance_transform(i,True).translation
            p = u.Vector(math.floor(xyz.x/100)*100+50,math.floor(xyz.y/100)*100+50,xyz.z)
            c = grid.get_grass_map_sample(p)
            if (c.source.name=='DISTRIBUTION' and not c.landscape_normal_weight and not c.landscape_dry_weight
                    and (c.coordinates.x,c.coordinates.y) in unpainted):
                candidates.append((not c.has_landscape_weights,p))
    assert candidates,'No unpainted grass'
    outside,p = min(candidates,key=lambda v:(v[0],v[1].x,v[1].y))
    blank = sample(world,probe,report,'unpainted',p,row)
    assert blank['noDirectorByte']==0 and blank['typeByte']==(170 if blank['kind']=='DRY' else 85),blank
    collection = u.load_asset('/Game/Materials/MPC_GrassInteraction')
    moisture = u.MaterialLibrary.get_scalar_parameter_value(world,collection,'Moisture')
    try:
        trials = []
        for wet in (.2,.21):
            u.MaterialLibrary.set_scalar_parameter_value(world,collection,'Moisture',wet)
            yield
            yield
            trial = sample(world,probe,report,'moisture_threshold',p,row)
            assert trial['noDirectorByte']==0 and abs(trial['moisture']-wet)<.001,trial
            assert trial['kind']==('DRY' if wet<=.2 else 'NORMAL'),trial
            trials.append(trial)
        compare(trials[1],trials[0])
    finally:
        u.MaterialLibrary.set_scalar_parameter_value(world,collection,'Moisture',moisture)
    report['outsideBake']=outside
    report['unpaintedLandscapeWeights']=[0,0]
    # Change only a PIE proxy, regenerate it, and keep its painted weights.
    for x in range(-12,13):
        p = u.Vector(x*100+50,50,100)
        cell = grid.get_grass_map_sample(p)
        if cell.source.name=='LANDSCAPE' and cell.type.name=='NORMAL' and not grid.get_cell_at_location(p).burnt:
            break
    else:
        raise AssertionError('Missing green PCG tile')
    comp,_,_ = nearest_blade(world,p)
    pcg = comp.get_owner().get_component_by_class(u.PCGComponent)
    assert pcg and prop(pcg,'generated')
    green = sample(world,probe,report,'before_tag',p,row)
    tags = [tag for tag in prop(pcg,'component_tags') if not str(tag).startswith('RTPS.Grass.')]
    pcg.set_editor_property('component_tags',tags+[u.Name('RTPS.Grass.Dry')])
    pcg.cleanup_local(True)
    for _ in range(300):
        if not prop(pcg,'generated'):
            break
        yield
    assert not prop(pcg,'generated')
    pcg.generate_local(True)
    for _ in range(600):
        if prop(pcg,'generated') and grid.get_grass_map_sample(p).source.name=='PCG':
            break
        yield
    for _ in range(5):
        yield
    dry = sample(world,probe,report,'pcg_override',p,row)
    assert dry['source']=='PCG' and green['paintDryNormal']==dry['paintDryNormal'] and dry['paintDryNormal'][1]>=.5,dry
    compare(green,dry)
    report.update(pcgOverride=True,result='PASS')
