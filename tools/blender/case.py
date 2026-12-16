"""The Acid-303 case in Blender (Cycles): a square-cornered box in warm gold moulded plastic, as the 303's, with shallow
moulded sections and a seam under the name strip, printed and aged. The controls are not modelled here: they are the
1.0.2 skin's own, laid on the render by tools/make_acid_skin.py.

    blender -b --factory-startup -P case.py -- scene.json ink.png grime.png wear.png out.png samples scale

1 Blender unit = 100 screen pixels. The camera is orthographic and tilted TILT degrees so the case shows its front edge;
the face (z = 0) maps exactly onto the layout's pixel coordinates."""
import json
import math
import os
import sys

import bpy
import numpy as np
from mathutils import Vector

SCENE, INK, GRIME, WEAR, OUT, SAMPLES, SCALE = sys.argv[sys.argv.index("--") + 1:][:7]
SAMPLES, SCALE = int(SAMPLES), int(SCALE)
with open(SCENE) as f:
    S = json.load(f)
W, H = S["size"]
TILT = math.radians(13)
CHAMFER = 5.0       # the case's moulded edge, px
BOX_DEPTH = 70.0
WELL_DEPTH = 3.0    # the sections' step
GRID = 1.5          # face mesh vertices per pixel
PLASTIC = (1.00, 0.64, 0.21)        # warm gold, a satin brass tone (linear)


def X(px): return (px - W / 2) / 100.0
def Y(py): return (H / 2 - py) / 100.0 / math.cos(TILT)


# ------------------------------------------------------------------------------------------------ scene, camera, light
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
sc.cycles.device = "CPU"
sc.cycles.samples = SAMPLES
sc.cycles.use_adaptive_sampling = True
sc.cycles.use_denoising = True
sc.cycles.denoiser = "OPENIMAGEDENOISE"
sc.view_settings.view_transform = "Standard"
sc.view_settings.look = "None"
sc.render.image_settings.file_format = "PNG"
sc.render.image_settings.color_mode = "RGB"
sc.render.resolution_x, sc.render.resolution_y = W * SCALE, H * SCALE

cam_d = bpy.data.cameras.new("cam")
cam_d.type = "ORTHO"
cam_d.ortho_scale = W / 100.0
cam = bpy.data.objects.new("cam", cam_d)
cam.rotation_euler = (TILT, 0, 0)
cam.location = (0, -30 * math.sin(TILT), 30 * math.cos(TILT))
sc.collection.objects.link(cam)
sc.camera = cam

world = bpy.data.worlds.new("studio")
sc.world = world
world.use_nodes = True
nt = world.node_tree
tc = nt.nodes.new("ShaderNodeTexCoord")
sep = nt.nodes.new("ShaderNodeSeparateXYZ")
ramp = nt.nodes.new("ShaderNodeValToRGB")
nt.links.new(tc.outputs["Generated"], sep.inputs[0])
nt.links.new(sep.outputs[2], ramp.inputs[0])
el = ramp.color_ramp.elements
el[0].position, el[0].color = 0.0, (0.02, 0.019, 0.018, 1)
el[1].position, el[1].color = 1.0, (0.38, 0.36, 0.33, 1)
e = el.new(0.55)
e.color = (0.24, 0.225, 0.205, 1)
nt.links.new(ramp.outputs[0], nt.nodes["Background"].inputs[0])


def area(name, loc, size, power, color=(1, 1, 1), size_y=None, at=(0, 0, 0)):
    d = bpy.data.lights.new(name, "AREA")
    d.size = size
    if size_y:
        d.shape, d.size_y = "RECTANGLE", size_y
    d.energy, d.color = power, color
    o = bpy.data.objects.new(name, d)
    o.location = loc
    o.rotation_euler = (Vector(at) - o.location).to_track_quat("-Z", "Y").to_euler()
    sc.collection.objects.link(o)


area("key", (-6.8, 5.0, 5.4), 2.6, 260, (1.0, 0.965, 0.92))                  # top left: the shadows
area("sheen", (0.0, 5.0, 11.0), 14.0, 245, size_y=7.0, at=(0.3, 0.0, 0))     # the broad soft light
area("fill", (8.0, -3.0, 6.0), 6.0, 95, (0.90, 0.93, 1.0))
area("rim", (1.0, 7.5, 2.0), 9.0, 50, size_y=1.0)                            # the top edge's glint
area("lip", (-2.0, -8.0, 0.8), 11.0, 45, size_y=1.2, at=(0, -3.0, -0.4))     # and the front's


# ------------------------------------------------------------------------------------------------ materials
def case_plastic(name, printed):
    """Warm-gold painted ABS: a satin finish with a faint metallic fleck and a fine moulded grain. With `printed`, the
    face: the ink texture covers the paint, then the dirt, then the scratches; vertex attributes mark the moulded edges,
    the section floors and the seam. Without it, the sides: the same plastic, soiled in patches."""
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    N, L = nt.nodes.new, nt.links.new
    b = nt.nodes["Principled BSDF"]
    geo = N("ShaderNodeNewGeometry")

    def noise(scale, detail):
        n = N("ShaderNodeTexNoise")
        n.inputs["Scale"].default_value = scale
        n.inputs["Detail"].default_value = detail
        L(geo.outputs["Position"], n.inputs["Vector"])
        return n.outputs["Fac"]

    def rng(src, lo, hi, fmin=0.3, fmax=0.7):
        r = N("ShaderNodeMapRange")
        r.inputs["From Min"].default_value, r.inputs["From Max"].default_value = fmin, fmax
        r.inputs["To Min"].default_value, r.inputs["To Max"].default_value = lo, hi
        L(src, r.inputs["Value"])
        return r.outputs["Result"]

    def math_(op, a, b_):
        n = N("ShaderNodeMath")
        n.operation = op
        for i, v in enumerate((a, b_)):
            if isinstance(v, (int, float)):
                n.inputs[i].default_value = v
            else:
                L(v, n.inputs[i])
        return n.outputs[0]

    def mix(fac, a, b_):
        n = N("ShaderNodeMix")
        n.data_type = "RGBA"
        for sock, v in ((n.inputs[0], fac), (n.inputs[6], a), (n.inputs[7], b_)):
            if isinstance(v, (int, float)):
                sock.default_value = v
            elif isinstance(v, tuple):
                sock.default_value = (*v, 1)
            else:
                L(v, sock)
        return n.outputs[2]

    fleck = noise(170.0, 2)         # the paint's metallic fleck, about a pixel
    mottle = noise(1.1, 4)          # the unevenness of a handled case
    tone = math_("MULTIPLY", rng(fleck, 0.945, 1.055), rng(mottle, 0.93, 1.035))
    scale = N("ShaderNodeVectorMath")
    scale.operation = "SCALE"
    scale.inputs[0].default_value = PLASTIC
    L(tone, scale.inputs["Scale"])
    colour = scale.outputs[0]
    rough = rng(fleck, 0.42, 0.50)
    bump = N("ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.22
    bump.inputs["Distance"].default_value = 0.0022
    L(noise(95.0, 3), bump.inputs["Height"])
    L(bump.outputs["Normal"], b.inputs["Normal"])
    b.inputs["Specular IOR Level"].default_value = 0.45
    if not printed:
        soil = rng(noise(2.6, 6), 0.0, 0.6, 0.45, 0.75)
        L(mix(soil, colour, (0.23, 0.18, 0.10)), b.inputs["Base Color"])
        L(rough, b.inputs["Roughness"])
        b.inputs["Metallic"].default_value = 0.14
        return m

    def attr(a):
        n = N("ShaderNodeAttribute")
        n.attribute_name = a
        return n.outputs["Fac"]

    uv = N("ShaderNodeUVMap")
    uv.uv_map = "print"

    def picture(path, data=False):
        tx = N("ShaderNodeTexImage")
        tx.image = bpy.data.images.load(path)
        if data:
            tx.image.colorspace_settings.name = "Non-Color"
        tx.extension = "EXTEND"
        tx.interpolation = "Cubic"
        L(uv.outputs["UV"], tx.inputs["Vector"])
        return tx

    cut, floor, seam = attr("cut"), attr("floor"), attr("seam")
    colour = mix(floor, colour, mix(0.035, colour, (0.0, 0.0, 0.0)))
    ink = picture(INK)
    colour = mix(ink.outputs["Alpha"], colour, ink.outputs["Color"])
    colour = mix(seam, colour, (0.03, 0.025, 0.018))
    dirt = picture(GRIME)
    soil = math_("MULTIPLY", dirt.outputs["Alpha"], math_("SUBTRACT", 1.0, math_("MULTIPLY", ink.outputs["Alpha"], 0.7)))
    colour = mix(soil, colour, dirt.outputs["Color"])
    marks = N("ShaderNodeSeparateColor")
    L(picture(WEAR, data=True).outputs["Color"], marks.inputs[0])
    pale, dark, gloss = marks.outputs[0], marks.outputs[1], marks.outputs[2]
    edge_wear = math_("MULTIPLY", cut, rng(noise(14.0, 5), 0.0, 0.85, 0.46, 0.66))    # the moulded edges, rubbed pale
    colour = mix(math_("MINIMUM", math_("ADD", math_("MULTIPLY", pale, 0.85), edge_wear), 1.0), colour, (0.88, 0.78, 0.52))
    colour = mix(math_("MULTIPLY", dark, 0.85), colour, (0.045, 0.036, 0.024))
    rough = math_("ADD", rough, math_("MULTIPLY", math_("SUBTRACT", gloss, 0.5), 0.55))
    rough = math_("SUBTRACT", rough, math_("MULTIPLY", cut, 0.12))
    cover = ink.outputs["Alpha"]
    rough = math_("ADD", math_("MULTIPLY", rough, math_("SUBTRACT", 1.0, cover)), math_("MULTIPLY", cover, 0.55))
    L(colour, b.inputs["Base Color"])
    L(rough, b.inputs["Roughness"])
    plain = math_("MULTIPLY", math_("SUBTRACT", 1.0, cover), math_("SUBTRACT", 1.0, dirt.outputs["Alpha"]))
    L(math_("MULTIPLY", plain, 0.16), b.inputs["Metallic"])
    # the scratches are cut into the surface
    deep = N("ShaderNodeBump")
    deep.inputs["Strength"].default_value = 0.35
    deep.inputs["Distance"].default_value = 0.006
    deep.invert = True
    L(math_("ADD", pale, dark), deep.inputs["Height"])
    L(bump.outputs["Normal"], deep.inputs["Normal"])
    L(deep.outputs["Normal"], b.inputs["Normal"])
    return m


M_FACE = case_plastic("face", True)
M_SIDE = case_plastic("side", False)
M_GROUND = bpy.data.materials.new("ground")
M_GROUND.use_nodes = True
_g = M_GROUND.node_tree.nodes["Principled BSDF"]
_g.inputs["Base Color"].default_value = (0.0015, 0.0015, 0.0016, 1)
_g.inputs["Roughness"].default_value = 0.9
_g.inputs["Specular IOR Level"].default_value = 0.05


# ------------------------------------------------------------------------------------------------ the case
def add(name, me, material, sharp=None):
    if sharp is not None:
        me.shade_smooth()
        me.set_sharp_from_angle(angle=math.radians(sharp))
    me.materials.append(material)
    sc.collection.objects.link(bpy.data.objects.new(name, me))


def inside(px, py, box):
    """Signed distance inside a rounded rectangle [x0, y0, x1, y1, r] (positive inside), on arrays."""
    x0, y0, x1, y1, r = box
    qx = np.abs(px - (x0 + x1) / 2) - ((x1 - x0) / 2 - r)
    qy = np.abs(py - (y0 + y1) / 2) - ((y1 - y0) / 2 - r)
    return -(np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - r)


def face():
    """The top face as one height field: the moulded edge, the sections' shallow steps and the seams."""
    fx0, fy0, fx1, fy1 = S["face"]
    nx, ny = int((fx1 - fx0) * GRID) + 1, int((fy1 - fy0) * GRID) + 1
    px, py = np.meshgrid(np.linspace(fx0, fx1, nx), np.linspace(fy0, fy1, ny))
    d = inside(px, py, [fx0, fy0, fx1, fy1, 0.0])
    z = -np.clip(CHAMFER - d, 0, CHAMFER)
    cut = (d < CHAMFER - 0.2).astype(np.float32)
    floor = np.zeros_like(z)
    seam = np.zeros_like(z)
    for box in S["wells"]:
        w = inside(px, py, box)
        z -= np.clip(w, 0, WELL_DEPTH)
        cut = np.maximum(cut, (w > 0.2) & (w < WELL_DEPTH - 0.2))
        floor = np.maximum(floor, (w >= WELL_DEPTH - 0.2).astype(np.float32))
    for sy in S["seams"]:                       # a moulded V groove across the case
        g = np.clip(3.2 - np.abs(py - sy), 0, 3.2)
        z -= g * 1.1
        seam = np.maximum(seam, (g > 2.4) * 0.6)

    co = np.empty((ny, nx, 3), np.float32)
    co[..., 0] = (px - W / 2) / 100
    co[..., 1] = (H / 2 - py) / 100 / math.cos(TILT)
    co[..., 2] = z / 100
    ids = np.arange(nx * ny).reshape(ny, nx)
    quads = np.stack([ids[:-1, :-1], ids[1:, :-1], ids[1:, 1:], ids[:-1, 1:]], axis=-1).reshape(-1, 4)
    me = bpy.data.meshes.new("face")
    me.vertices.add(nx * ny)
    me.vertices.foreach_set("co", co.reshape(-1))
    me.loops.add(quads.size)
    me.loops.foreach_set("vertex_index", quads.reshape(-1).astype(np.int32))
    me.polygons.add(len(quads))
    me.polygons.foreach_set("loop_start", (np.arange(len(quads)) * 4).astype(np.int32))
    me.update()
    me.validate()
    uv = me.uv_layers.new(name="print")
    uvs = np.stack([px / W, 1 - py / H], axis=-1).astype(np.float32).reshape(-1, 2)
    idx = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("vertex_index", idx)
    uv.data.foreach_set("uv", uvs[idx].reshape(-1))
    for name, values in (("cut", cut), ("floor", floor), ("seam", seam)):
        a = me.attributes.new(name, "FLOAT", "POINT")
        a.data.foreach_set("value", np.ascontiguousarray(values, np.float32).reshape(-1))
    add("face", me, M_FACE, sharp=24)

    # the sides, from the edge's foot down, with the shells' parting line; and what the case stands on
    levels = [(0, -CHAMFER), (0, -BOX_DEPTH * 0.34), (2.5, -BOX_DEPTH * 0.36), (2.5, -BOX_DEPTH * 0.40),
              (0, -BOX_DEPTH * 0.42), (0, -BOX_DEPTH + 4), (4, -BOX_DEPTH)]
    verts, faces = [], []
    for inset, zz in levels:
        verts += [(X(x), Y(y), zz / 100) for x, y in ((fx0 + inset, fy0 + inset), (fx1 - inset, fy0 + inset),
                                                       (fx1 - inset, fy1 - inset), (fx0 + inset, fy1 - inset))]
    for k in range(len(levels) - 1):
        for i in range(4):
            j = (i + 1) % 4
            faces.append((k * 4 + i, (k + 1) * 4 + i, (k + 1) * 4 + j, k * 4 + j))
    me = bpy.data.meshes.new("sides")
    me.from_pydata(verts, [], faces)
    add("sides", me, M_SIDE)
    z = -(BOX_DEPTH + 1) / 100
    me = bpy.data.meshes.new("ground")
    me.from_pydata([(-12, -7, z), (12, -7, z), (12, 7, z), (-12, 7, z)], [], [(0, 1, 2, 3)])
    add("ground", me, M_GROUND)


face()
sc.render.filepath = OUT
bpy.ops.render.render(write_still=True)
print("case: rendered", os.path.basename(OUT))
