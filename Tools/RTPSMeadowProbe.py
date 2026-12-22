"""Shared numerical probe of the live M_Grass3 bending expression. No saved assets."""
import math
import unreal as u

ml = u.MaterialEditingLibrary


def get(obj, key):
    return obj.get_editor_property(key)


def require(test, detail):
    if not test:
        raise AssertionError(detail)


def shader_probe(grass, report):
    # Compile the live WPO bend expression into an unsaved, unlit numerical probe.
    # Offset is zero because the world-space test vertex is already on the rest curve.
    def sources(node):
        return {str(get(pin, "input_name")): source for pin, source in
                zip(get(node, "inputs"), ml.get_inputs_for_material_expression(grass, node))}

    guard = ml.get_material_property_input_node(grass, u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    final = sources(guard)
    bend = final["Offset"]
    links = sources(bend)
    require(links["RootWS"] == final["RootWS"] and links["VertexWS"] == final["VertexWS"], "world coordinates")
    require(links["BladeT"] == sources(links["Offset"])["BladeT"], "wind/length input")
    require(str(get(links["Field"], "parameter_name")) == "MeadowBend", "field input")
    require(str(get(links["InvExtent"], "parameter_name")) == "MeadowInverseExtent", "scale input")
    report["wpo"] = [guard.get_name(), bend.get_name(), links["Offset"].get_name()]
    mat = u.new_object(u.Material)
    mat.set_editor_property("shading_model", u.MaterialShadingModel.MSM_UNLIT)

    def node(cls, **values):
        n = ml.create_material_expression(mat, cls)
        n.set_editor_properties(values)
        return n

    def link(a, b, k):
        require(ml.connect_material_expressions(a, "", b, k), k)

    pins = []
    for key in links:
        pin = u.CustomInput()
        pin.set_editor_property("input_name", key)
        pins.append(pin)
    delta = node(u.MaterialExpressionCustom, code=get(bend, "code"), inputs=pins,
                 output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    for key in ("RootWS", "VertexWS"):
        link(node(u.MaterialExpressionVectorParameter, parameter_name=key), delta, key)
    for key in ("InvExtent", "BladeT"):
        link(node(u.MaterialExpressionScalarParameter, parameter_name=key), delta, key)
    link(node(u.MaterialExpressionConstant3Vector), delta, "Offset")
    link(node(u.MaterialExpressionTextureObjectParameter, parameter_name="Field",
              texture=get(links["Field"], "texture")), delta, "Field")
    # Encode signed centimetres for an emissive output.
    scale = node(u.MaterialExpressionMultiply, const_b=1.0 / 100.0)
    bias = node(u.MaterialExpressionAdd, const_b=0.5)
    link(delta, scale, "A")
    link(scale, bias, "A")
    require(ml.connect_material_property(bias, "", u.MaterialProperty.MP_EMISSIVE_COLOR), "probe output")
    ml.recompile_material(mat)
    return mat


def pos(v):
    return [round(a, 3) for a in (v.x, v.y, v.z)]


def nearest_blade(world, point):
    best = 150.0
    chosen = None
    for comp in u.ObjectIterator(u.InstancedStaticMeshComponent):
        if comp.get_world() != world or not comp.get_instance_count():
            continue
        mesh = get(comp, "static_mesh")
        if not mesh or mesh.get_name() != "SM_Grass":
            continue
        for idx in comp.get_instances_overlapping_sphere(point, 85.0, True):
            tr = comp.get_instance_transform(idx, True)
            diff = tr.translation - point
            dist = math.hypot(diff.x, diff.y)
            if dist < best:
                best, chosen = dist, (comp, idx, tr)
    require(chosen and best < 18, ("nearest grass", best))
    return chosen


def rest_tip(comp, idx, tr):
    # The same per-instance rest length convention used by FGrassShape::GetRestCurve.
    material = comp.get_material(0)
    param = material.get_scalar_parameter_value
    stride = get(comp, "num_custom_data_floats")
    data = get(comp, "per_instance_sm_custom_data")

    def lerp(name, slot):
        alpha = data[idx*stride+slot] if slot < stride else 0
        return param(name + " Min") * (1-alpha) + param(name + " Max") * alpha

    mx, mz = lerp("Mid Point", 0), lerp("Curve", 1)
    height = param("Grass Height")
    length = (2*height + math.hypot(mx, mz) + math.hypot(height-mx, mz)) / 3
    tip = tr.transform_location(u.Vector(height * 100 * abs(tr.scale3d.x) / length, 0, 0))
    require(tip.z > tr.translation.z, ("blade height", pos(tip), pos(tr.translation)))
    return tip
