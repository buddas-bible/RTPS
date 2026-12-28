"""Create the second, battle-only post-tonemap pass. Never edit the shared meadow graph."""
import unreal as u

folder = "/Game/BossEncounter/Direction"
name = "M_PP_DuelInk"
lib = u.MaterialEditingLibrary


def enum(cls, value):
    return next(getattr(cls, k) for k in dir(cls) if k.replace("_", "").lower() == value.lower())


def create():
    if u.EditorAssetLibrary.does_asset_exist(folder + "/" + name):
        raise RuntimeError("Refusing to overwrite " + name)
    mat = u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, u.Material, u.MaterialFactoryNew())
    mat.set_editor_properties(dict(material_domain=enum(u.MaterialDomain, "MDPostProcess"), blendable_priority=15))
    assert mat.get_editor_property("blendable_location") == enum(u.BlendableLocation, "BLSceneColorAfterTonemapping")
    inputs = {}
    for key, scene in (("Frame", "PostProcessInput0"), ("Depth", "SceneDepth"),
                       ("TaggedZ", "CustomDepth"), ("MaskId", "CustomStencil")):
        n = lib.create_material_expression(mat, u.MaterialExpressionSceneTexture, -1180, 165*len(inputs))
        n.set_editor_property("scene_texture_id", enum(u.SceneTextureId, "PPI" + scene))
        inputs[key] = n
    for key in ("Dusk", "Night", "Windup", "Flaming"):
        n = lib.create_material_expression(mat, u.MaterialExpressionScalarParameter, -1180, 165*len(inputs))
        n.set_editor_property("parameter_name", key)
        inputs[key] = n
    pins = []
    for key in inputs:
        pin = u.CustomInput()
        pin.set_editor_property("input_name", key)
        pins.append(pin)
    code = """
// Display-referred. Preserve orange fire, deep char and the sky when grading the meadow.
float3 src = Frame.rgb;
float z = Depth.r;
float luma = dot(src,float3(.2126,.7152,.0722));
float hot = smoothstep(.08,.36,src.r-src.g)*smoothstep(.42,.84,src.r);
float surface = (1-smoothstep(11500,22000,z))*(1-hot);
float leaf = smoothstep(.005,.085,src.g-max(src.b,.85*src.r));
float3 dawn = float3(.015,.041,.006)*leaf*smoothstep(.1,.35,luma);
float3 amber = src*float3(.065,-.012,-.068)+float3(.024,.008,.004);
float3 blue = float3(.025,.049,.085)*(1-smoothstep(.13,.54,luma)) + src*float3(-.04,.014,.055);
float3 terrain = src + surface*lerp(lerp(dawn,amber,Dusk),blue,Night);
float id = MaskId.r;
if (id < 210.5 || id > 214.5 || z>12000 || abs(z-TaggedZ.r)>max(1.25,z*.001))
    return terrain;

// One inside contour, never draw an occluded weapon through a body or through the ground.
bool blade = id > 212.5;
bool boss = abs(id-212)<.5 || abs(id-214)<.5;
float tell = boss ? Windup : 0;
float2 uv = GetDefaultSceneTextureUV(Parameters,25);
float2 px = GetSceneTextureBufferSize(25).zw * (boss ? 1.35+tell : 1.0);
float edge = 0;
[unroll] for(int i=0;i<4;i++) {
    float2 off = float2(i==0?1:i==1?-1:0,i==2?1:i==3?-1:0);
    float other = SceneTextureLookup(ClampSceneTextureUV(uv+off*px,25),25,false).r;
    edge = max(edge,saturate(abs(other-id)));
}
if (blade) {
    float3 steel = lerp(src,float3(.54,.70,.84),boss ? .32 : .2);
    float3 bevel = boss ? float3(1,.85,.55) : float3(.73,.94,1);
    float3 core = lerp(steel,bevel,.25*tell);
    if (boss) {
        core = lerp(core,float3(1,.29,.034)+luma*float3(0,.26,.045),Flaming);
        bevel = lerp(bevel,float3(1,.69,.16),Flaming);
    }
    return lerp(core,bevel,edge*(.64+.34*tell));
}
// Grey armor with a narrow moonlit rim. Keep glowing cracks above the steel palette.
float3 grey = float3(.84,.91,1)*(.086 + .69*luma + .048*Night);
float3 body = boss ? lerp(src,grey,.76*(1-hot)) : src*float3(.93,1,1.04);
float3 rimInk = boss ? lerp(float3(.09,.073,.084),float3(.56,.69,.84),Night)
                   : lerp(float3(.035,.115,.14),float3(.18,.44,.49),Night);
rimInk = lerp(rimInk,float3(.94,.84,.66),tell*.72);
return lerp(body,rimInk,edge*(boss ? .76 : .55)*(1-.6*hot));
"""
    node = lib.create_material_expression(mat, u.MaterialExpressionCustom, -590, 0)
    node.set_editor_properties(dict(code=code, inputs=pins, description="Meadow | blade, armor and grazing light",
                                    output_type=u.CustomMaterialOutputType.CMOT_FLOAT3))
    for key, expr in inputs.items():
        assert lib.connect_material_expressions(expr, "", node, key)
    assert lib.connect_material_property(node, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    lib.recompile_material(mat)
    assert u.EditorAssetLibrary.save_loaded_asset(mat, False)
    u.log("B15_INK_CREATED")


create()
