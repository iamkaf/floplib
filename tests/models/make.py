# make.py: floplib's test models, made by headless Blender.
#
#   blender -b --factory-startup --python tests/models/make.py -- tests/models
#
# Each is a small low-poly car, built from numbers here, so they are made
# again the same way: car.glb (named wheel and light nodes, one wheel mesh
# used four times), textured.glb (a PNG livery, a JPEG roof and a
# roughness map the importer drops), painted.glb (vertex colours),
# animated.glb (the wheels spin, the body bobs, the lights blink: linear,
# cubic and step keys; it loops), skinned.glb (an aerial bent by two bones), and
# kit-body.glb and kit-wheel.glb, two parts of a kit sharing one atlas:
# socket_* empties, a cutout card, a texture used twice, colliders
# (OMI_physics_shape and OMI_physics_body, written into the JSON after
# Blender, which has no exporter for them).
import bpy, bmesh, math, os, sys

out = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else "."
tmp = os.path.join(out, ".images")


def fresh():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.scene.render.fps = 24


def material(name, rgba, metal=0.0, rough=0.5, emit=None, alpha=None):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    p = m.node_tree.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = rgba
    p.inputs["Metallic"].default_value = metal
    p.inputs["Roughness"].default_value = rough
    if emit:
        p.inputs["Emission Color"].default_value = emit + (1.0,)
        p.inputs["Emission Strength"].default_value = 1.0
    if alpha is not None:
        p.inputs["Alpha"].default_value = alpha
        m.blend_method = "BLEND"
    return m


def texture(m, img, socket="Base Color", noncolor=False):
    t = m.node_tree.nodes.new("ShaderNodeTexImage")
    t.image = img
    if noncolor:
        img.colorspace_settings.name = "Non-Color"
    p = m.node_tree.nodes["Principled BSDF"]
    m.node_tree.links.new(t.outputs["Color"], p.inputs[socket])


def image(name, w, h, paint, fmt, alpha=False):
    img = bpy.data.images.new(name, w, h, alpha=alpha)
    px = []
    for y in range(h):
        for x in range(w):
            px += paint(x, y)
    img.pixels = px
    os.makedirs(tmp, exist_ok=True)
    path = os.path.join(tmp, name + (".png" if fmt == "PNG" else ".jpg"))
    img.filepath_raw = path
    img.file_format = fmt
    img.save()
    img = bpy.data.images.load(path)
    img.pack()
    return img


def obj(name, mesh, parent=None, at=(0, 0, 0)):
    o = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(o)
    o.parent = parent
    o.location = at
    return o


def prism(bm, profile, half, mats, uvl=None):
    """Extrude a side profile [(y, z)...] across x = -half .. half. mats:
    (caps, sides) material slots, or a function of the side's index."""
    n = len(profile)
    L = [bm.verts.new((-half, y, z)) for y, z in profile]
    R = [bm.verts.new((half, y, z)) for y, z in profile]
    f = bm.faces.new(L[::-1]); f.material_index = mats[0]
    f = bm.faces.new(R); f.material_index = mats[0]
    for i in range(n):
        j = (i + 1) % n
        f = bm.faces.new((L[i], L[j], R[j], R[i]))
        f.material_index = mats[1](i) if callable(mats[1]) else mats[1]


def box(bm, c, s, mat):
    r = bmesh.ops.create_cube(bm, size=1.0)
    for v in r["verts"]:
        v.co = (c[0] + v.co[0] * s[0], c[1] + v.co[1] * s[1], c[2] + v.co[2] * s[2])
    for f in {f for v in r["verts"] for f in v.link_faces}:
        f.material_index = mat


# The car faces -y in Blender, which is +z in glTF.
BODY = [(-2.0, 0.25), (-2.05, 0.55), (-1.2, 0.75), (1.6, 0.8), (2.0, 0.65), (2.0, 0.25)]
CABIN = [(-0.9, 0.75), (-0.3, 1.25), (0.9, 1.25), (1.5, 0.8)]


def body_mesh(mats, roof=None):
    """mats: paint, glass, (roof). The cabin's roof is its own slot when roof is given."""
    me = bpy.data.meshes.new("body")
    for m in mats:
        me.materials.append(m)
    bm = bmesh.new()
    prism(bm, BODY, 0.9, (0, 0))
    prism(bm, CABIN, 0.75, (1, lambda i: (2 if roof else 0) if i == 1 else 1))
    bm.to_mesh(me)
    bm.free()
    return me


def box_uvs(me):
    """Texture coordinates projected along each face's main axis."""
    uv = me.uv_layers.new(name="UVMap")
    for p in me.polygons:
        n = p.normal
        ax = max(range(3), key=lambda k: abs(n[k]))
        for li in p.loop_indices:
            co = me.vertices[me.loops[li].vertex_index].co
            if ax == 0:      # the sides: along the car and up
                u, v = (co.y + 2.1) / 4.2, co.z / 1.3
            elif ax == 2:    # the bonnet, roof and boot from above
                u, v = (co.y + 2.1) / 4.2, (co.x + 0.9) / 1.8
            else:            # nose and tail
                u, v = (co.x + 0.9) / 1.8, co.z / 1.3
            uv.data[li].uv = (u, v)


def lights_mesh(name, y, mat):
    me = bpy.data.meshes.new(name)
    me.materials.append(mat)
    bm = bmesh.new()
    for x in (-0.6, 0.6):
        box(bm, (x, y, 0.5), (0.3, 0.06, 0.12), 0)
    bm.to_mesh(me)
    bm.free()
    return me


def wheel_mesh(tyre, rim):
    me = bpy.data.meshes.new("wheel")
    me.materials.append(tyre)
    me.materials.append(rim)
    bm = bmesh.new()
    r = bmesh.ops.create_cone(bm, cap_ends=True, segments=12, radius1=0.34, radius2=0.34, depth=0.25)
    for v in r["verts"]:
        v.co = (v.co[2], v.co[0], v.co[1])     # its axle along x
    for f in bm.faces:
        if len(f.verts) > 4:
            f.material_index = 1
    bm.to_mesh(me)
    bm.free()
    return me


def car(mats, body=None):
    root = obj("car", None)
    obj("body", body or body_mesh([mats["paint"], mats["glass"]]), root)
    w = wheel_mesh(mats["tyre"], mats["rim"])
    for name, x, y in (("wheel_fl", 0.85, -1.3), ("wheel_fr", -0.85, -1.3),   # facing -y, its left is +x
                       ("wheel_rl", 0.85, 1.3), ("wheel_rr", -0.85, 1.3)):
        obj(name, w, root, (x, y, 0.34))
    obj("lights_front", lights_mesh("lights_front", -2.04, mats["head"]), root)
    obj("lights_rear", lights_mesh("lights_rear", 2.0, mats["tail"]), root)
    return root


def mats():
    return {
        "paint": material("paint", (0.8, 0.05, 0.03, 1), metal=0.6, rough=0.35),
        "glass": material("glass", (0.05, 0.1, 0.2, 1), rough=0.05, alpha=0.6),
        "tyre": material("tyre", (0.02, 0.02, 0.02, 1), rough=0.9),
        "rim": material("rim", (0.6, 0.6, 0.62, 1), metal=1.0, rough=0.3),
        "head": material("headlight", (1, 0.95, 0.8, 1), emit=(1, 0.95, 0.8)),
        "tail": material("taillight", (0.6, 0.0, 0.0, 1), emit=(0.9, 0.05, 0.02)),
    }


def export(name, **kw):
    bpy.ops.export_scene.gltf(filepath=os.path.join(out, name), export_format="GLB",
                              export_yup=True, export_apply=False, **kw)


# ---------------------------------------------------------------- car.glb
fresh()
car(mats())
export("car.glb", export_animations=False)

# ---------------------------------------------------------------- textured.glb
fresh()
m = mats()


def livery(x, y):     # 128 x 64: cream, a blue band, a white number disc
    u, v = x / 128, y / 64
    c = (0.9, 0.85, 0.7)
    if 0.3 < v < 0.45:
        c = (0.05, 0.15, 0.6)
    if (u - 0.5) ** 2 * 4 + (v - 0.38) ** 2 < 0.012:
        c = (1, 1, 1)
    if abs(u - 0.5) < 0.012 and abs(v - 0.38) < 0.08:
        c = (0.05, 0.05, 0.05)
    return [c[0], c[1], c[2], 1.0]


def roofimg(x, y):    # 64 x 64: a chequer over a gradient: more than 256 colours, so stored as RGB
    k = ((x >> 3) + (y >> 3)) & 1
    g = x / 63
    return [0.9, 0.8 - 0.5 * g, 0.1 + 0.3 * g, 1] if k else [0.1, 0.1, 0.1 + 0.2 * g, 1]


paint = material("livery", (1, 1, 1, 1), rough=0.5)
texture(paint, image("livery", 128, 64, livery, "PNG"))
texture(paint, image("grime", 16, 16, lambda x, y: [((x * 7 + y * 3) % 16) / 15] * 3 + [1], "PNG"),
        "Roughness", noncolor=True)
roof = material("roof", (1, 1, 1, 1))
texture(roof, image("roof", 64, 64, roofimg, "JPEG"))
me = body_mesh([paint, m["glass"], roof], roof=True)
box_uvs(me)
car(m, me)
export("textured.glb", export_animations=False, export_image_format="AUTO")

# ---------------------------------------------------------------- painted.glb
fresh()
m = mats()
paint = material("painted", (1, 1, 1, 1), rough=0.5)
a = paint.node_tree.nodes.new("ShaderNodeVertexColor")
a.layer_name = "Col"
paint.node_tree.links.new(a.outputs["Color"], paint.node_tree.nodes["Principled BSDF"].inputs["Base Color"])
me = body_mesh([paint, m["glass"]])
col = me.color_attributes.new("Col", "BYTE_COLOR", "CORNER")
for p in me.polygons:
    for li in p.loop_indices:
        co = me.vertices[me.loops[li].vertex_index].co
        t = (co.y + 2.1) / 4.2          # nose to tail: orange to purple, darker low down
        k = 0.4 + 0.6 * co.z / 1.25
        col.data[li].color = ((1.0 - 0.6 * t) * k, (0.5 - 0.45 * t) * k, (0.05 + 0.8 * t) * k, 1.0)
car(m, me)
export("painted.glb", export_animations=False, export_vertex_color="ACTIVE")

# ---------------------------------------------------------------- animated.glb
fresh()
root = car(mats())
sc = bpy.context.scene
sc.frame_start, sc.frame_end = 1, 49


def keys(o, path, frames, interp):
    for f, v in frames:
        setattr(o, path, v)
        o.keyframe_insert(path, frame=f)
    for fc in o.animation_data.action.fcurves:
        if fc.data_path == path:
            for k in fc.keyframe_points:
                k.interpolation = interp


for o in root.children:
    if o.name.startswith("wheel_"):
        o.rotation_mode = "QUATERNION"
        keys(o, "rotation_quaternion",
             [(1 + 6 * i, (math.cos(-i * math.pi / 8), math.sin(-i * math.pi / 8), 0, 0)) for i in range(9)],
             "LINEAR")
    elif o.name == "body":
        keys(o, "location", [(1, (0, 0, 0)), (13, (0, 0, 0.06)), (25, (0, 0, 0)), (37, (0, 0, 0.06)), (49, (0, 0, 0))],
             "BEZIER")
    elif o.name.startswith("lights_"):
        keys(o, "scale", [(1, (1, 1, 1)), (13, (0.2, 0.2, 0.2)), (25, (1, 1, 1)), (37, (0.2, 0.2, 0.2)), (49, (1, 1, 1))],
             "CONSTANT")
export("animated.glb", export_animations=True, export_force_sampling=False,
       export_animation_mode="ACTIVE_ACTIONS", export_nla_strips=False)

# ---------------------------------------------------------------- skinned.glb
fresh()
arm = bpy.data.armatures.new("rig")
rig = obj("aerial_rig", arm)
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode="EDIT")
b0 = arm.edit_bones.new("base"); b0.head, b0.tail = (0, 0, 0), (0, 0, 0.6)
b1 = arm.edit_bones.new("tip"); b1.head, b1.tail = (0, 0, 0.6), (0, 0, 1.2); b1.parent = b0
bpy.ops.object.mode_set(mode="OBJECT")
me = bpy.data.meshes.new("aerial")
me.materials.append(material("aerial", (0.1, 0.1, 0.1, 1)))
bm = bmesh.new()
for i in range(6):
    box(bm, (0, 0, 0.1 + 0.2 * i), (0.04, 0.04, 0.2), 0)
bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-4)
bm.to_mesh(me)
bm.free()
aer = obj("aerial", me, rig)
mod = aer.modifiers.new("rig", "ARMATURE"); mod.object = rig
g0, g1 = aer.vertex_groups.new(name="base"), aer.vertex_groups.new(name="tip")
for v in me.vertices:
    t = min(max((v.co.z - 0.3) / 0.6, 0.0), 1.0)
    g0.add([v.index], 1 - t, "REPLACE"); g1.add([v.index], t, "REPLACE")
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode="POSE")
pb = rig.pose.bones["tip"]
pb.rotation_mode = "QUATERNION"
for f, a in ((1, 0.0), (13, 0.5), (25, 0.0)):
    pb.rotation_quaternion = (math.cos(a / 2), math.sin(a / 2), 0, 0)
    pb.keyframe_insert("rotation_quaternion", frame=f)
bpy.ops.object.mode_set(mode="OBJECT")
rig.animation_data.action.name = "sway"
export("skinned.glb", export_animations=True, export_force_sampling=False, export_skins=True)

# ---------------------------------------------------------------- kit-body.glb, kit-wheel.glb
import json, struct


def atlas_px(x, y):   # 32 x 16: four opaque blocks on the left; a diamond on clear on the right
    if x < 16:
        return [[0.8, 0.1, 0.1, 1], [0.95, 0.95, 0.9, 1], [0.1, 0.2, 0.7, 1], [0.1, 0.1, 0.1, 1]][(x >> 3) + 2 * (y >> 3)]
    d = abs(x - 23.5) + abs(y - 7.5)
    return [1.0, 0.8, 0.1, 1] if d < 5 else [0.2, 0.2, 0.2, 1] if d < 7 else [0, 0, 0, 0]


def uv_all(me, u0, u1):
    """box_uvs squeezed into u0 .. u1 of the atlas"""
    box_uvs(me)
    for d in me.uv_layers[0].data:
        d.uv = (u0 + d.uv[0] * (u1 - u0), d.uv[1])


def kit_material(name, img, alpha=False):
    m = material(name, (1, 1, 1, 1), rough=1.0)
    t = m.node_tree.nodes.new("ShaderNodeTexImage")
    t.image = img
    t.interpolation = "Closest"
    p = m.node_tree.nodes["Principled BSDF"]
    m.node_tree.links.new(t.outputs["Color"], p.inputs["Base Color"])
    if alpha:
        m.node_tree.links.new(t.outputs["Alpha"], p.inputs["Alpha"])
    m.use_backface_culling = False
    return m


def patch(name, fix):
    """the .glb's JSON, changed by fix(json), written back"""
    path = os.path.join(out, name)
    b = open(path, "rb").read()
    jl = struct.unpack_from("<I", b, 12)[0]
    j = json.loads(b[20:20 + jl])
    rest = b[20 + jl:]
    fix(j)
    js = json.dumps(j, separators=(",", ":")).encode()
    js += b" " * (-len(js) % 4)
    open(path, "wb").write(b"glTF" + struct.pack("<II", 2, 20 + len(js) + len(rest)) + struct.pack("<I", len(js)) + b"JSON" + js + rest)


def physics(j, shapes, bodies):
    j.setdefault("extensionsUsed", []).extend(["OMI_physics_shape", "OMI_physics_body"])
    j.setdefault("extensions", {})["OMI_physics_shape"] = {"shapes": shapes}
    for name, body, t in bodies:
        j["nodes"].append({"name": name, "translation": t, "extensions": {"OMI_physics_body": body}})
        j["scenes"][0]["nodes"].append(len(j["nodes"]) - 1)


fresh()
atlas = image("kit atlas", 32, 16, atlas_px, "PNG", alpha=True)
paint, trim, card = kit_material("kit paint", atlas), kit_material("kit trim", atlas), kit_material("kit card", atlas, alpha=True)
me = body_mesh([paint, trim])
uv_all(me, 0.0, 0.5)
root = obj("kit body", me)
cm = bpy.data.meshes.new("card")
cm.materials.append(card)
bm = bmesh.new()
vs = [bm.verts.new(v) for v in ((-0.4, 0.2, 1.25), (0.4, 0.2, 1.25), (0.4, 0.2, 1.65), (-0.4, 0.2, 1.65))]
bm.faces.new(vs)
bm.to_mesh(cm)
bm.free()
uv = cm.uv_layers.new(name="UVMap")
for li, (u, v) in enumerate(((0.5, 0.0), (1.0, 0.0), (1.0, 1.0), (0.5, 1.0))):
    uv.data[li].uv = (u, v)
obj("kit card", cm, root)
for name, x, y, turn in (("socket_wheel_FL", 0.85, -1.3, math.pi), ("socket_wheel_FR", -0.85, -1.3, 0.0),
                         ("socket_roof", 0.0, 0.3, 0.0)):
    e = obj(name, None, root, (x, y, 0.34 if "wheel" in name else 1.25))
    e.rotation_euler = (0, 0, turn)
export("kit-body.glb", export_animations=False, export_image_format="AUTO")


def fix_body(j):
    mats = {m["name"]: m for m in j["materials"]}
    c = mats["kit card"]
    c["alphaMode"], c["alphaCutoff"], c["doubleSided"] = "MASK", 0.5, True
    src = j["textures"][c["pbrMetallicRoughness"]["baseColorTexture"]["index"]]
    j["samplers"].append({"magFilter": 9728, "minFilter": 9728, "wrapS": 33071, "wrapT": 33071})
    j["textures"].append({"source": src["source"], "sampler": len(j["samplers"]) - 1})   # the same pixels, clamped
    c["pbrMetallicRoughness"]["baseColorTexture"]["index"] = len(j["textures"]) - 1
    t = mats["kit trim"]["pbrMetallicRoughness"]["baseColorTexture"]
    j["textures"].append(dict(j["textures"][t["index"]]))                                # the same texture again
    t["index"] = len(j["textures"]) - 1
    body = next(i for i, m in enumerate(j["meshes"]) if m["name"] == "body")
    physics(j, [{"type": "convex", "convex": {"mesh": body}}, {"type": "box", "box": {"size": [0.6, 0.4, 0.8]}}],
            [("Collision", {"motion": {"type": "static"}, "collider": {"shape": 0}}, [0, 0, 0]),
             ("Pit trigger", {"trigger": {"shape": 1}}, [0, 0.2, 2.5])])


patch("kit-body.glb", fix_body)

fresh()
atlas = image("kit atlas", 32, 16, atlas_px, "PNG", alpha=True)
w = wheel_mesh(kit_material("kit tyre", atlas), kit_material("kit rim", atlas))
uv_all(w, 0.0, 0.5)
obj("kit wheel", w)
export("kit-wheel.glb", export_animations=False, export_image_format="AUTO")
patch("kit-wheel.glb", lambda j: physics(j, [{"type": "box", "box": {"size": [0.25, 0.68, 0.68]}}],
                                         [("Collision", {"motion": {"type": "kinematic"}, "collider": {"shape": 0}}, [0, 0, 0])]))

# animated.glb's animation loops: glTF's extras.loop, which the importer keeps (FORMAT.md, Animation)
patch("animated.glb", lambda j: j["animations"][0].setdefault("extras", {}).update(loop=True))

import shutil
shutil.rmtree(tmp, ignore_errors=True)
