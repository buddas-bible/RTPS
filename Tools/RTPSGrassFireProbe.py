"""Read the runtime fire texture only from editor verification scripts."""
import math

import unreal as u


def key(pos):
    return math.floor(pos.x / 100), math.floor(pos.y / 100)


def build_probe():
    # Only used by this test. No render target or synchronous readback in gameplay.
    lib = u.MaterialEditingLibrary
    mat = u.new_object(u.Material)
    mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)
    sampler = lib.create_material_expression(mat, u.MaterialExpressionTextureSampleParameter2D)
    sampler.set_editor_property("texture", u.load_asset("/Engine/EngineResources/Black"))
    sampler.set_editor_property("parameter_name", "Probe")
    assert lib.connect_material_property(sampler, "R", u.MaterialProperty.MP_EMISSIVE_COLOR)
    lib.recompile_material(mat)
    return mat


def read_state(probe, world, texture, locations):
    lib = u.RenderingLibrary
    inst = u.MaterialLibrary.create_dynamic_material_instance(world, probe)
    inst.set_texture_parameter_value("Probe", texture)
    rt = lib.create_render_target2d(world, 2048, 2048, u.TextureRenderTargetFormat.RTF_RGBA16F)
    lib.draw_material_to_render_target(world, rt, inst)
    try:
        return {k: lib.read_render_target_raw_pixel(world, rt, 1024 + key(p)[0], 1024 + key(p)[1]).r
                for k, p in locations.items()}
    finally:
        lib.release_render_target2d(rt)
