"""Create missing Ash Knight B10 materials and windup cue in UE."""
import math
import random
import struct
import wave
from pathlib import Path
import unreal as u

tools = u.AssetToolsHelpers.get_asset_tools()
ml = u.MaterialEditingLibrary
dest = "/Game/BossEncounter/Materials"


def make(name, shader, armor=False):
    if u.EditorAssetLibrary.does_asset_exist(dest + "/" + name):
        if armor:
            m = u.load_asset(dest + "/" + name)
            node = ml.get_material_property_input_node(m, u.MaterialProperty.MP_EMISSIVE_COLOR)
            # Only repair the first generated graph, never overwrite artist edits.
            previous = shader.replace("crackWeight", "line")
            if isinstance(node, u.MaterialExpressionCustom) and node.get_editor_property("code").strip() == previous.strip():
                node.set_editor_property("code", shader)
                ml.recompile_material(m)
                assert u.EditorAssetLibrary.save_loaded_asset(m, False)
                u.log("B10_FISSURES_REPAIRED")
        return
    m = tools.create_asset(name, dest, u.Material, u.MaterialFactoryNew())
    m.set_editor_properties(dict(shading_model=u.MaterialShadingModel.MSM_UNLIT,
                                 blend_mode=u.BlendMode.BLEND_ADDITIVE, two_sided=not armor))
    if armor:
        ml.set_material_usage(m, u.MaterialUsage.MATUSAGE_SKELETAL_MESH)
    params = dict(Coords=u.MaterialExpressionTextureCoordinate, Clock=u.MaterialExpressionTime)
    if not armor:
        params["Tint"] = u.MaterialExpressionVertexColor
    pins = []
    for key in params:
        pin = u.CustomInput()
        pin.set_editor_property("input_name", key)
        pins.append(pin)
    c = ml.create_material_expression(m, u.MaterialExpressionCustom, -480, 0)
    c.set_editor_properties(dict(inputs=pins, code=shader, description=name,
                                 output_type=u.CustomMaterialOutputType.CMOT_FLOAT3))
    for i, (key, cls) in enumerate(params.items()):
        assert ml.connect_material_expressions(ml.create_material_expression(m, cls, -850, i*200), "", c, key)
    assert ml.connect_material_property(c, "", u.MaterialProperty.MP_EMISSIVE_COLOR)
    ml.recompile_material(m)
    assert u.EditorAssetLibrary.save_loaded_asset(m, False)


make("M_KnightEmber", """
// U spans the blade, V fades away from the hot edge. Negative U marks trail or sparks.
if (Coords.x < 0) return Tint.rgb * 5.0;
float x = Coords.x * 38.0;
float y = Coords.y;
float t = Clock * 8.0;
float wave = sin(x - t + 3*y) + 0.6*sin(x*2.3 + 1.7*t - y*5) + 0.45*sin(4*x - t*2);
float f = 1.0 - smoothstep(0.04, 0.72 + 0.19*wave, y);
return lerp(float3(4,0.18,0.01),float3(6,2,0.12),f*f) * f * smoothstep(0.0,0.08,Coords.x);
""")
make("M_AshFissures", """
float2 p = Coords.xy * 21;
p += 0.18*sin(p.yx*3.7)+0.045*sin(p.yx*11.0);
float2 f = frac(p);
float a=8, b=8;
[unroll] for(int i=-1;i<=1;++i) [unroll] for(int j=-1;j<=1;++j) {
    float2 q=float2(i,j);
    float2 k=floor(p)+q;
    float2 s=frac(sin(float2(dot(k,float2(41,73)),dot(k,float2(19,113))))*531.29);
    float2 v=q+0.15+0.7*s-f;
    float d=dot(v,v);
    b=min(b,max(a,d)); a=min(a,d);
}
float crackWeight=1-smoothstep(0.005,0.042,b-a);
float mask=smoothstep(0.45,1.35,sin(p.x*0.9)+sin(0.65*p.y+0.22*p.x));
return float3(3.1,0.38,0.024)*crackWeight*mask*(0.85+0.15*sin(Clock*4+p.x));
""", True)

# A short rising steel rasp with a low weight shift, synthesized locally.
audio = "/Game/BossEncounter/Audio"
if not u.EditorAssetLibrary.does_asset_exist(audio + "/S_KnightDraw"):
    path = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_saved_dir())) / "S_KnightDraw.wav"
    rng = random.Random(71)
    samples = bytearray()
    lp = 0
    for i in range(17280):
        t = i / 48000
        lp = .75*lp + .25*rng.uniform(-1, 1)
        tone = sum(math.sin(math.tau*(f*t+50*t*t)) for f in (722, 1137, 1863))
        v = (1-math.exp(-300*t)) * (1-t/.36)**2 * (.13*tone + .6*lp + .32*math.sin(420*t))
        samples += struct.pack("<h", round(31000*v))
    with wave.open(str(path), "wb") as w:
        w.setparams((1, 2, 48000, 0, "NONE", ""))
        w.writeframes(samples)
    task = u.AssetImportTask()
    task.set_editor_properties(dict(filename=str(path), destination_path=audio, automated=True, save=True))
    tools.import_asset_tasks([task])
    assert u.EditorAssetLibrary.does_asset_exist(audio + "/S_KnightDraw")
u.log("B10_ASSETS_READY")
