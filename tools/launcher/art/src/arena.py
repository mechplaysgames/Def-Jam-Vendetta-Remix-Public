"""The launcher's arena: an underground ring before the doors open, modelled and rendered with Blender's Python module.
One render gives four pictures, one per group of lights, which the launcher adds together live (arena.frag).

    pip install bpy                (5.3.1 was used; needs the Python version that release asks for)
    python3 textures.py <tex>
    python3 arena.py <tex> <out> [width] [samples]
    python3 mix.py <out> ..

<out> gets house.exr, ring.exr, red.exr, gold.exr and arena.txt (where the lamps and the poster are in the picture).
"""
import bpy, math, os, random, sys
import mathutils
from bpy_extras.object_utils import world_to_camera_view

TEX, OUT = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
WIDTH = int(sys.argv[3]) if len(sys.argv) > 3 else 2560
SAMPLES = int(sys.argv[4]) if len(sys.argv) > 4 else 256
os.makedirs(OUT, exist_ok=True)
random.seed(4)
V = mathutils.Vector

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
col = scene.collection


# ---- materials -----------------------------------------------------------------------------------------------------
def material(name, colour=(0.5, 0.5, 0.5), rough=0.6, metal=0.0, **more):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes['Principled BSDF']
    b.inputs['Base Color'].default_value = (*colour, 1)
    b.inputs['Roughness'].default_value = rough
    b.inputs['Metallic'].default_value = metal
    for k, v in more.items():
        b.inputs[k.replace('_', ' ')].default_value = v
    return m


class Nodes:
    """Short names for building node trees."""
    def __init__(self, m):
        self.t, self.b = m.node_tree, m.node_tree.nodes['Principled BSDF']

    def new(self, kind, **sockets):
        n = self.t.nodes.new(kind)
        for k, v in sockets.items():
            n.inputs[k.replace('_', ' ')].default_value = v
        return n

    def link(self, a, b):
        self.t.links.new(a, b)

    def picture(self, name, colour=True):
        n = self.t.nodes.new('ShaderNodeTexImage')
        n.image = bpy.data.images.load(os.path.join(TEX, name), check_existing=True)
        n.extension = 'CLIP'
        if not colour:
            n.image.colorspace_settings.name = 'Non-Color'
        return n

    def ramp(self, source, a, b, lo, hi):
        n = self.t.nodes.new('ShaderNodeMapRange')
        for k, v in (('From Min', a), ('From Max', b), ('To Min', lo), ('To Max', hi)):
            n.inputs[k].default_value = v
        self.link(source, n.inputs['Value'])
        return n.outputs['Result']

    def mix(self, factor, a, b, blend='MIX'):
        n = self.t.nodes.new('ShaderNodeMix')
        n.data_type, n.blend_type = 'RGBA', blend
        for sock, v in ((n.inputs[0], factor), (n.inputs[6], a), (n.inputs[7], b)):
            if isinstance(v, bpy.types.NodeSocket):
                self.link(v, sock)
            else:
                sock.default_value = v
        return n.outputs[2]

    def bump(self, height, strength, distance, under=None):
        n = self.new('ShaderNodeBump', Strength=strength, Distance=distance)
        self.link(height, n.inputs['Height'])
        if under is not None:
            self.link(under, n.inputs['Normal'])
        return n.outputs['Normal']


def brick(name, picture=None, place=None):
    """Painted-over brick; `picture` is laid on it, placed by (left, bottom, width, height) in UV metres."""
    m = material(name, rough=0.85)
    n = Nodes(m)
    uv = n.new('ShaderNodeTexCoord').outputs['UV']
    br = n.new('ShaderNodeTexBrick', Scale=1.0, Mortar_Size=0.012, Mortar_Smooth=0.35, Brick_Width=0.30, Row_Height=0.10,
               Color1=(0.20, 0.075, 0.05, 1), Color2=(0.105, 0.045, 0.035, 1), Mortar=(0.075, 0.066, 0.06, 1))
    n.link(uv, br.inputs['Vector'])
    big = n.new('ShaderNodeTexNoise', Scale=0.7, Detail=8.0, Roughness=0.65)
    n.link(uv, big.inputs['Vector'])
    fine = n.new('ShaderNodeTexNoise', Scale=28.0, Detail=6.0, Roughness=0.7)
    n.link(uv, fine.inputs['Vector'])
    c = n.mix(n.ramp(big.outputs['Fac'], 0.35, 0.68, 0.0, 0.85), br.outputs['Color'], (0.035, 0.028, 0.028, 1))
    if picture:
        x, y, w, h = place
        mp = n.new('ShaderNodeMapping')
        mp.inputs['Location'].default_value = (-x / w, -y / h, 0)
        mp.inputs['Scale'].default_value = (1 / w, 1 / h, 1)
        n.link(uv, mp.inputs['Vector'])
        p = n.picture(picture)
        n.link(mp.outputs['Vector'], p.inputs['Vector'])
        c = n.mix(p.outputs['Alpha'], c, p.outputs['Color'])
    n.link(c, n.b.inputs['Base Color'])
    nrm = n.bump(br.outputs['Fac'], -0.9, 0.018)
    n.link(n.bump(fine.outputs['Fac'], 0.35, 0.012, nrm), n.b.inputs['Normal'])
    return m


def concrete():
    m = material('floor', rough=0.6)
    n = Nodes(m)
    uv = n.new('ShaderNodeTexCoord').outputs['Object']
    big = n.new('ShaderNodeTexNoise', Scale=0.42, Detail=5.0, Roughness=0.55)
    fine = n.new('ShaderNodeTexNoise', Scale=7.0, Detail=9.0, Roughness=0.7)
    crack = n.new('ShaderNodeTexVoronoi', Scale=0.33)
    crack.feature = 'DISTANCE_TO_EDGE'
    wob = n.new('ShaderNodeTexNoise', Scale=2.2, Detail=6.0)
    n.link(uv, wob.inputs['Vector'])
    n.link(n.mix(0.16, uv, wob.outputs['Color'], 'LINEAR_LIGHT'), crack.inputs['Vector'])
    for t in (big, fine):
        n.link(uv, t.inputs['Vector'])
    wet = n.ramp(big.outputs['Fac'], 0.50, 0.58, 0.0, 1.0)
    c = n.mix(n.ramp(fine.outputs['Fac'], 0.3, 0.7, 0.0, 1.0), (0.055, 0.052, 0.05, 1), (0.12, 0.112, 0.105, 1))
    c = n.mix(n.ramp(crack.outputs['Distance'], 0.0, 0.012, 0.85, 0.0), c, (0.012, 0.011, 0.011, 1))
    c = n.mix(wet, c, (0.022, 0.021, 0.022, 1))
    n.link(c, n.b.inputs['Base Color'])
    n.link(n.ramp(wet, 0.0, 1.0, 0.52, 0.045), n.b.inputs['Roughness'])
    dry = n.new('ShaderNodeBump', Distance=0.01)
    n.link(n.ramp(wet, 0.0, 1.0, 0.45, 0.012), dry.inputs['Strength'])
    n.link(fine.outputs['Fac'], dry.inputs['Height'])
    n.link(dry.outputs['Normal'], n.b.inputs['Normal'])
    return m


def printed(name, picture, rough, colour_gain=1.0):
    m = material(name, rough=rough)
    n = Nodes(m)
    p = n.picture(picture)
    n.link(n.new('ShaderNodeTexCoord').outputs['UV'], p.inputs['Vector'])
    n.link(p.outputs['Color'], n.b.inputs['Base Color'])
    cloth = n.new('ShaderNodeTexNoise', Scale=5.0, Detail=5.0)
    n.link(n.new('ShaderNodeTexCoord').outputs['Object'], cloth.inputs['Vector'])
    n.link(n.bump(cloth.outputs['Fac'], 0.25, 0.05), n.b.inputs['Normal'])
    return m


def worn(name, colour, rough=0.45, metal=0.6, rust=0.5):
    m = material(name, colour, rough, metal)
    n = Nodes(m)
    t = n.new('ShaderNodeTexNoise', Scale=3.5, Detail=10.0, Roughness=0.72)
    n.link(n.new('ShaderNodeTexCoord').outputs['Object'], t.inputs['Vector'])
    f = n.ramp(t.outputs['Fac'], 0.52, 0.64, 0.0, rust)
    n.link(n.mix(f, (*colour, 1), (0.10, 0.038, 0.018, 1)), n.b.inputs['Base Color'])
    n.link(n.ramp(f, 0.0, 1.0, rough, 0.9), n.b.inputs['Roughness'])
    return m


BRICK_BACK = brick('back wall', 'mural.png', (12.1, 1.55, 9.6, 4.0))
BRICK_LEFT = brick('left wall', 'tags.png', (8.0, 0.8, 7.0, 3.5))
BRICK = brick('brick')
FLOOR = concrete()
STEEL = worn('steel', (0.055, 0.06, 0.066), 0.42, 0.75, 0.75)
TRUSS = material('truss', (0.42, 0.43, 0.45), 0.34, 0.95)
BLACK = material('black paint', (0.016, 0.016, 0.018), 0.38, 0.1)
CHAIR = worn('chair', (0.15, 0.155, 0.17), 0.36, 0.7, 0.45)
ROPE = material('rope', (0.55, 0.012, 0.02), 0.32, 0.0, Coat_Weight=0.4)
PAD = material('pad', (0.40, 0.012, 0.018), 0.36, 0.0, Coat_Weight=0.3)
PADW = material('pad white', (0.62, 0.6, 0.57), 0.4)
LEATHER = material('leather', (0.014, 0.011, 0.011), 0.5, 0.0, Coat_Weight=0.25)
CONC = material('ceiling', (0.05, 0.047, 0.045), 0.9)
BLOCKS = material('concrete block', (0.16, 0.15, 0.14), 0.9)
GLASS = material('window', (0.02, 0.03, 0.045), 0.25)


# ---- shapes --------------------------------------------------------------------------------------------------------
def add(name, verts, faces, mat, uvs=None, parent=None):
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in verts], [], faces)
    if uvs:
        layer = me.uv_layers.new()
        for loop, uv in zip(layer.data, uvs):
            loop.uv = uv
    me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    col.objects.link(o)
    o.parent = parent
    return o


def quad(name, a, b, c, d, mat, uv=((0, 0), (1, 0), (1, 1), (0, 1)), parent=None):
    return add(name, [a, b, c, d], [(0, 1, 2, 3)], mat, uv, parent)


def box(name, centre, size, mat, parent=None, bevel=0.0, turn=0.0):
    x, y, z = (s / 2 for s in size)
    vs = [(i * x, j * y, k * z) for k in (-1, 1) for i, j in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    o = add(name, vs, [(3, 2, 1, 0), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)], mat, None, parent)
    o.location, o.rotation_euler = centre, (0, 0, turn)
    if bevel:
        b = o.modifiers.new('b', 'BEVEL')
        b.width, b.segments = bevel, 3
        smooth(o)
    return o


def smooth(o):
    for p in o.data.polygons:
        p.use_smooth = True


def tube(name, points, radius, mat, parent=None, round_corners=False, segs=5):
    c = bpy.data.curves.new(name, 'CURVE')
    c.dimensions, c.bevel_depth, c.bevel_resolution, c.use_fill_caps = '3D', radius, segs, True
    if round_corners:
        s = c.splines.new('BEZIER')
        s.bezier_points.add(len(points) - 1)
        for p, q in zip(s.bezier_points, points):
            p.co, p.handle_left_type, p.handle_right_type = q, 'AUTO', 'AUTO'
        s.resolution_u = 14
    else:
        s = c.splines.new('POLY')
        s.points.add(len(points) - 1)
        for p, q in zip(s.points, points):
            p.co = (*q, 1)
    c.materials.append(mat)
    o = bpy.data.objects.new(name, c)
    col.objects.link(o)
    o.parent = parent
    return o


def beam_i(name, a, b, size, mat, up=V((0, 0, 1))):
    """A steel I-beam from a to b."""
    a, b = V(a), V(b)
    along = (b - a).normalized()
    side = along.cross(up).normalized() if abs(along.dot(up)) < 0.9 else V((1, 0, 0))
    high = side.cross(along).normalized()
    w, h, t = size, size * 1.15, size * 0.11
    p = [(-w, -h), (w, -h), (w, -h + 2 * t), (t, -h + 2 * t), (t, h - 2 * t), (w, h - 2 * t), (w, h), (-w, h), (-w, h - 2 * t),
         (-t, h - 2 * t), (-t, -h + 2 * t), (-w, -h + 2 * t)]
    vs = [e + side * (x / 2) + high * (y / 2) for e in (a, b) for x, y in p]
    n = len(p)
    return add(name, vs, [(i, (i + 1) % n, n + (i + 1) % n, n + i) for i in range(n)], mat)


# ---- the room ------------------------------------------------------------------------------------------------------
XL, XR, YF, YB, H = -9.5, 15.0, -12.0, 9.5, 7.6
quad('floor', (XL, YF, 0), (XR, YF, 0), (XR, YB, 0), (XL, YB, 0), FLOOR)
quad('ceiling', (XL, YB, H), (XR, YB, H), (XR, YF, H), (XL, YF, H), CONC)
quad('right wall', (XR, YB, 0), (XR, YF, 0), (XR, YF, H), (XR, YB, H), BRICK, ((0, 0), (YB - YF, 0), (YB - YF, H), (0, H)))
quad('left wall', (XL, YF, 0), (XL, YB, 0), (XL, YB, H), (XL, YF, H), BRICK_LEFT, ((0, 0), (YB - YF, 0), (YB - YF, H), (0, H)))


def wall_with_windows(windows, z0, z1):
    """The back wall, with openings from z0 to z1."""
    def piece(x0, x1, za, zb):
        quad('back', (x0, YB, za), (x1, YB, za), (x1, YB, zb), (x0, YB, zb), BRICK_BACK,
             tuple((x - XL, z) for x, z in ((x0, za), (x1, za), (x1, zb), (x0, zb))))
    piece(XL, XR, 0, z0)
    piece(XL, XR, z1, H)
    edges = [XL] + [e for w in windows for e in w] + [XR]
    for i in range(0, len(edges), 2):
        piece(edges[i], edges[i + 1], z0, z1)
    for x0, x1 in windows:
        d = 0.45
        for a, b in (((x0, z0), (x1, z0)), ((x1, z0), (x1, z1)), ((x1, z1), (x0, z1)), ((x0, z1), (x0, z0))):
            quad('reveal', (a[0], YB, a[1]), (b[0], YB, b[1]), (b[0], YB + d, b[1]), (a[0], YB + d, a[1]), BLOCKS)
        n = round((x1 - x0) / 0.42)
        for i in range(n + 1):
            x = x0 + (x1 - x0) * i / n
            box('bar', (x, YB + 0.3, (z0 + z1) / 2), (0.05 if i % 3 else 0.09, 0.05, z1 - z0), BLACK)
        for i in range(5):
            box('bar', ((x0 + x1) / 2, YB + 0.3, z0 + (z1 - z0) * i / 4), (x1 - x0, 0.05, 0.05), BLACK)
        for i in range(n):                               # some panes are boarded up or painted over
            for k in range(4):
                if random.random() < 0.12:
                    box('pane', (x0 + (x1 - x0) * (i + 0.5) / n, YB + 0.32, z0 + (z1 - z0) * (k + 0.5) / 4),
                        ((x1 - x0) / n, 0.02, (z1 - z0) / 4), GLASS)


WINDOWS = [(-8.6, -5.6), (-4.2, -1.2), (0.6, 3.6), (5.4, 8.4), (10.2, 13.2)]
wall_with_windows(WINDOWS, 5.55, 7.1)
for x in (-5.0, 12.4):
    for y in (-2.6, 5.4):
        beam_i('column', (x, y, 0), (x, y, H), 0.36, STEEL)
        box('foot', (x, y, 0.04), (0.6, 0.6, 0.08), STEEL)
for y in (-7.5, -2.6, 1.4, 5.4):
    beam_i('beam', (XL, y, H - 0.35), (XR, y, H - 0.35), 0.42, STEEL)
for x in (-5.0, 1.0, 6.6, 12.4):
    beam_i('joist', (x, YF, H - 0.08), (x, YB, H - 0.08), 0.24, STEEL)
for z, r, m in ((5.05, 0.13, STEEL), (4.74, 0.07, BLACK), (4.58, 0.045, STEEL)):     # pipes along the back wall
    tube('pipe', [(XL, YB - 0.25, z), (XR, YB - 0.25, z)], r, m)
    for x in range(-8, 15, 3):
        box('clip', (x, YB - 0.13, z), (0.06, 0.28, r * 2.5), STEEL)
tube('duct', [(XL + 0.8, YF, 6.2), (XL + 0.8, YB, 6.2)], 0.38, STEEL, segs=8)
tube('downpipe', [(XL + 0.2, 3.4, 0), (XL + 0.2, 3.4, H)], 0.09, STEEL)

# ---- the ring ------------------------------------------------------------------------------------------------------
RING = bpy.data.objects.new('ring', None)
col.objects.link(RING)
RING.location, RING.rotation_euler = (2.95, 0.7, 0), (0, 0, math.radians(33))
R, MAT_Z, POST = 3.05, 1.12, 2.95                       # half its width, the mat's height, half the distance between posts
MAT = printed('mat', 'mat.png', 0.75)
APRON = printed('apron', 'apron.png', 0.7)
quad('mat', (-R, -R, MAT_Z), (R, -R, MAT_Z), (R, R, MAT_Z), (-R, R, MAT_Z), MAT, parent=RING)
corners = [V((-R, -R, 0)), V((R, -R, 0)), V((R, R, 0)), V((-R, R, 0))]
for i in range(4):
    a, b = corners[i], corners[(i + 1) % 4]
    out = (b - a).normalized().cross(V((0, 0, 1)))
    n = 90                                               # the apron: cloth with folds towards its lower edge
    vs, uv, fs = [], [], []
    for k in range(5):
        f = k / 4
        for j in range(n + 1):
            u = j / n
            fold = 0.018 * (1 - f) * (math.sin(u * 61 + i) + 0.6 * math.sin(u * 143 + 2 * i))
            vs.append(a.lerp(b, u) + out * (0.02 + fold + 0.05 * (1 - f)) + V((0, 0, 0.05 + f * (MAT_Z - 0.05))))
    for k in range(4):
        for j in range(n):
            p = k * (n + 1) + j
            fs.append((p, p + 1, p + n + 2, p + n + 1))
            uv += [(j / n, k / 4), ((j + 1) / n, k / 4), ((j + 1) / n, (k + 1) / 4), (j / n, (k + 1) / 4)]
    smooth(add('apron', vs, fs, APRON, uv, RING))
    tube('edge', [a + V((0, 0, MAT_Z)), b + V((0, 0, MAT_Z))], 0.035, BLACK, RING)
ROPES = (0.46, 0.84, 1.22)
posts = [V((-POST, -POST, 0)), V((POST, -POST, 0)), V((POST, POST, 0)), V((-POST, POST, 0))]
for i, p in enumerate(posts):
    out = V((p.x, p.y, 0)).normalized()
    tube('post', [p + out * 0.10, p + out * 0.10 + V((0, 0, MAT_Z + 1.42))], 0.062, TRUSS, RING, segs=8)
    tube('cap', [p + out * 0.10 + V((0, 0, MAT_Z + 1.42)), p + out * 0.10 + V((0, 0, MAT_Z + 1.47))], 0.075, BLACK, RING, segs=8)
    a, b = posts[i], posts[(i + 1) % 4]
    for k, z in enumerate(ROPES):
        side = (b - a).normalized()
        sag = V((0, 0, -0.02))
        pts = [a + side * 0.34 + V((0, 0, MAT_Z + z)), a.lerp(b, 0.5) + V((0, 0, MAT_Z + z)) + sag, b - side * 0.34 + V((0, 0, MAT_Z + z))]
        tube('rope', pts, 0.026, ROPE, RING, True, 6)
        for e, s in ((a, 1), (b, -1)):
            tube('turnbuckle', [e + V((0, 0, MAT_Z + z)), e + side * s * 0.36 + V((0, 0, MAT_Z + z))], 0.013, TRUSS, RING)
        # the corner pad, set across the corner
        c = p - out * 0.17 + V((0, 0, MAT_Z + z))
        pad = box('pad', c, (0.13, 0.36, 0.25), PAD if k != 1 else PADW, RING, 0.045, math.atan2(out.y, out.x))
    for u in (0.33, 0.67):                               # the ties that hold the ropes together
        q = a.lerp(b, u)
        tube('tie', [q + V((0, 0, MAT_Z + ROPES[0])), q + V((0, 0, MAT_Z + ROPES[2] - 0.02))], 0.010, PADW, RING)

# steps at the near corner
STEPS = bpy.data.objects.new('steps', None)
col.objects.link(STEPS)
STEPS.parent, STEPS.location, STEPS.rotation_euler = RING, (R + 0.55, -R + 0.9, 0), (0, 0, 0)
for k in range(3):
    box('step', (0.28 - k * 0.28, 0, 0.14 + 0.14 * k), (0.30, 0.95, 0.28 + 0.28 * k), STEEL, STEPS, 0.012)

# ---- the title belt, hung over the near corner post -----------------------------------------------------------------
GOLD = material('gold', (0.95, 0.60, 0.18), 0.22, 1.0)
nb = Nodes(GOLD)
pic = nb.picture('belt.png', False)
nb.link(nb.new('ShaderNodeTexCoord').outputs['UV'], pic.inputs['Vector'])
nb.link(nb.bump(pic.outputs['Color'], 1.0, 0.035), nb.b.inputs['Normal'])
nb.link(nb.mix(nb.ramp(pic.outputs['Color'], 0.2, 0.36, 1.0, 0.0), (0.98, 0.62, 0.20, 1), (0.16, 0.035, 0.018, 1)), nb.b.inputs['Base Color'])
PLAIN_GOLD = material('gold rim', (0.95, 0.60, 0.18), 0.25, 1.0)
BELT = bpy.data.objects.new('belt', None)
col.objects.link(BELT)
BELT.parent, BELT.rotation_euler = RING, (0, 0, -math.pi / 4)
BELT.location = posts[0] + V((-0.0707, -0.0707, MAT_Z + 1.46))


def strap(width, x0, front, back):
    """Leather over the post: down the front by `front`, down the back by `back`."""
    prof = [(-0.090, -front), (-0.094, -front * 0.5), (-0.090, -0.05), (-0.066, 0.020), (0, 0.040), (0.066, 0.020), (0.090, -0.05), (0.094, -back)]
    vs = [(x0 + s * width / 2, y, z) for y, z in prof for s in (-1, 1)]
    o = add('strap', vs, [(2 * i, 2 * i + 1, 2 * i + 3, 2 * i + 2) for i in range(len(prof) - 1)], LEATHER, None, BELT)
    th = o.modifiers.new('t', 'SOLIDIFY')
    th.thickness = 0.014
    sub = o.modifiers.new('s', 'SUBSURF')
    sub.render_levels = sub.levels = 2
    smooth(o)


def plate(x, z, rx, rz, mat, y=-0.112, thick=0.018):
    n = 72
    vs, uv = [], []
    for ring, (f, d) in enumerate(((1.0, 0.0), (0.985, -thick * 0.8), (0.95, -thick))):
        for i in range(n):
            a = i * math.tau / n
            vs.append((x + rx * f * math.cos(a), y + d, z + rz * f * math.sin(a)))
    vs.append((x, y - thick * 1.25, z))
    fs = [(k * n + i, k * n + (i + 1) % n, (k + 1) * n + (i + 1) % n, (k + 1) * n + i) for k in range(2) for i in range(n)]
    fs += [(2 * n + i, 2 * n + (i + 1) % n, 3 * n) for i in range(n)]
    for f in fs:
        for v in f:
            uv.append((0.5 + (vs[v][0] - x) / rx / 2, 0.5 + (vs[v][2] - z) / rz / 2))
    smooth(add('plate', vs, fs, mat, uv, BELT))


strap(0.30, 0.0, 0.98, 0.55)
plate(0.0, -0.42, 0.29, 0.29, GOLD)
plate(0.0, -0.42, 0.303, 0.303, PLAIN_GOLD, -0.106, 0.012)
plate(0.0, -0.84, 0.115, 0.065, PLAIN_GOLD, -0.104)

# ---- the lighting rig: a square truss with 24 lamps, one for each achievement ----------------------------------------
RIG = bpy.data.objects.new('rig', None)
col.objects.link(RIG)
RIG_Z = 4.75
RIG.parent, RIG.location = RING, (0, 0, RIG_Z)
T = 2.55
rc = [V((-T, -T, 0)), V((T, -T, 0)), V((T, T, 0)), V((-T, T, 0))]
s = 0.17
lamps = []
for i in range(4):
    a, b = rc[i], rc[(i + 1) % 4]
    along = (b - a).normalized()
    side = along.cross(V((0, 0, 1)))
    off = [side * x + V((0, 0, z)) for x, z in ((-s, -s), (s, -s), (s, s), (-s, s))]
    for o in off:
        tube('chord', [a + o - along * s, b + o + along * s], 0.024, TRUSS, RIG)
    n = 13
    for f in range(4):
        zig = []
        for j in range(n + 1):
            zig.append(a.lerp(b, j / n) + off[(f + j) % 2 if f == 0 else [f, (f + 1) % 4][j % 2]])
        tube('lace', zig, 0.011, TRUSS, RIG)
    for j in range(6):
        p = a.lerp(b, (j + 0.75) / 6.5) + V((0, 0, -s))
        aim = (V((p.x * 0.25, p.y * 0.25, -4.0)) - p).normalized()
        q = p + V((0, 0, -0.20))
        tube('yoke', [p, q], 0.016, BLACK, RIG)
        tube('can', [q - aim * 0.13, q + aim * 0.20], 0.092, BLACK, RIG, segs=8)
        lamps.append((q + aim * 0.205, aim))
    tube('chain', [a + V((0, 0, s)), a + V((0, 0, H - RIG_Z))], 0.014, STEEL, RIG)

# ---- chairs --------------------------------------------------------------------------------------------------------
def chair_mesh():
    o = bpy.data.objects.new('chair', None)
    parts = []
    for x in (-0.21, 0.21):
        parts.append(tube('leg', [(x, -0.20, 0.0), (x, 0.10, 0.52), (x, 0.24, 0.86)], 0.012, CHAIR, None, True, 3))
        parts.append(tube('leg', [(x * 0.92, 0.28, 0.0), (x * 0.92, -0.17, 0.45)], 0.012, CHAIR, None, False, 3))
    parts.append(tube('top', [(-0.21, 0.24, 0.86), (0.21, 0.24, 0.86)], 0.012, CHAIR, None, False, 3))
    parts.append(tube('bar', [(-0.20, 0.20, 0.10), (0.20, 0.20, 0.10)], 0.009, CHAIR, None, False, 3))
    parts.append(box('seat', (0, -0.01, 0.455), (0.41, 0.40, 0.022), CHAIR, None, 0.01))
    back = box('back', (0, 0.205, 0.735), (0.40, 0.018, 0.20), CHAIR, None, 0.008)
    back.rotation_euler = (math.radians(-20), 0, 0)
    parts.append(back)
    deps = bpy.context.evaluated_depsgraph_get()
    me_all = []
    for p in parts:
        me = bpy.data.meshes.new_from_object(p.evaluated_get(deps))
        me.transform(p.matrix_world if p.type == 'CURVE' else mathutils.Matrix.LocRotScale(p.location, p.rotation_euler, None))
        me_all.append(me)
        bpy.data.objects.remove(p)
    verts, faces = [], []
    for me in me_all:
        base = len(verts)
        verts += [v.co[:] for v in me.vertices]
        faces += [tuple(base + i for i in f.vertices) for f in me.polygons]
    me = bpy.data.meshes.new('chair')
    me.from_pydata(verts, [], faces)
    me.materials.append(CHAIR)
    return me


CHAIR_MESH = chair_mesh()


def chair(x, y, turn, tilt=(0, 0), z=0.0, parent=None):
    o = bpy.data.objects.new('chair', CHAIR_MESH)
    o.location, o.rotation_euler, o.parent = (x, y, z), (tilt[0], tilt[1], turn), parent
    col.objects.link(o)


for side in range(4):                                    # rows on every side of the ring, facing it
    ang = side * math.pi / 2
    for row in range(3 if side != 0 else 1):
        for k in range(-5, 6):
            x, y = k * 0.62 + random.uniform(-0.05, 0.05), 5.1 + row * 0.95 + random.uniform(-0.07, 0.07)
            p = mathutils.Matrix.Rotation(ang + math.pi, 3, 'Z') @ V((x, y, 0))
            w = mathutils.Matrix.Rotation(RING.rotation_euler.z, 3, 'Z') @ p + RING.location
            if not (XL + 0.6 < w.x < XR - 0.6 and w.y < YB - 0.6) or random.random() < 0.05:
                continue
            if w.y < -4.2 and w.x > -3.4 or abs(w.x + 5.0) < 0.6 or w.x > 6.2 and w.y < -2:
                continue
            chair(w.x, w.y, ang + math.pi + RING.rotation_euler.z + random.uniform(-0.16, 0.16))
chair(-1.85, -3.55, math.radians(205), (math.radians(-88), 0), 0.24)   # one that was thrown
chair(0.55, -4.25, math.radians(-62))

# ---- the fight poster: a cloth banner, hung from a roof beam beside the ring, with two small lamps of its own ----
PW, PH, TURN = 1.00, 1.40, math.radians(-10)
PC, PX, PN = V((5.19, -2.6, 3.40)), V((math.cos(TURN), math.sin(TURN), 0)), V((math.sin(TURN), -math.cos(TURN), 0))


def on_banner(x, z, out=0.0):
    """A place on the banner: metres from its middle, and towards us."""
    return PC + PX * x + V((0, 0, z)) + PN * out


def banner(hem=0.028, nx=110, nz=150):
    """Loose cloth with the creases of being folded away. The launcher prints the poster on all of it but the hem."""
    w, h = PW + 2 * hem, PH + 2 * hem
    vs, uv = [], []
    for k in range(nz + 1):
        for j in range(nx + 1):
            u, v = j / nx, k / nz
            loose = math.sin(math.pi * v) ** 0.6
            out = 0.012 * loose * (math.sin(u * 11 + 1.3 * v) + 0.5 * math.sin(u * 23 - 2.0 * v + 1))
            out += 0.007 * loose * math.sin(v * 9 + u * 4)
            for crease in (abs(u - 0.5) * w, abs(v - 0.34) * h, abs(v - 0.67) * h):
                out += 0.005 * math.exp(-(crease / 0.013) ** 2)
            vs.append(on_banner((u - 0.5) * w, (v - 0.5) * h, out))
    fs = [(k * (nx + 1) + j, k * (nx + 1) + j + 1, (k + 1) * (nx + 1) + j + 1, (k + 1) * (nx + 1) + j) for k in range(nz) for j in range(nx)]
    for f in fs:
        uv += [((i % (nx + 1)) / nx, (i // (nx + 1)) / nz) for i in f]
    smooth(add('banner', vs, fs, CLOTH, uv))
    top, low = h / 2 + 0.012, -h / 2 - 0.012
    for z in (top, low):
        tube('pole', [on_banner(-w / 2 - 0.04, z), on_banner(w / 2 + 0.04, z)], 0.018, BLACK, segs=8)
    for x in (-0.36, 0.36):
        q = on_banner(x, top)
        tube('chain', [q, V((q.x, q.y, H - 0.7))], 0.008, STEEL)
    spots = []
    for x in (-0.27, 0.27):                              # a lamp on a bent arm, looking back at the cloth
        tube('arm', [on_banner(x, top), on_banner(x, top + 0.12, 0.06), on_banner(x, top + 0.13, 0.25), on_banner(x, top + 0.08, 0.36)], 0.007, BLACK, None, True)
        at, aim = on_banner(x, top + 0.08, 0.36), (on_banner(x * 0.9, -0.2) - on_banner(x, top + 0.08, 0.36)).normalized()
        tube('shade', [at - aim * 0.04, at + aim * 0.055], 0.038, BLACK, segs=8)
        spots.append((at + aim * 0.06, aim))
    return spots


CLOTH = material('banner cloth', rough=0.85)
nc = Nodes(CLOTH)
stain = nc.new('ShaderNodeTexNoise', Scale=2.9, Detail=9.0, Roughness=0.68)
nc.link(nc.new('ShaderNodeTexCoord').outputs['Object'], stain.inputs['Vector'])
nc.link(nc.mix(nc.ramp(stain.outputs['Fac'], 0.42, 0.66, 0.0, 0.75), (0.74, 0.72, 0.68, 1), (0.40, 0.35, 0.29, 1)), nc.b.inputs['Base Color'])
BANNER_LAMPS = banner()
PQ = [on_banner(x * PW / 2, z * PH / 2) for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))]

# ---- camera ----------------------------------------------------------------------------------------------------------
cam = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
col.objects.link(cam)
scene.camera = cam
cam.location, cam.rotation_euler = (0.95, -8.1, 2.1), (math.radians(90), 0, math.radians(-6))
cam.data.lens, cam.data.shift_y, cam.data.shift_x = 24, 0.062, 0.0
cam.data.dof.use_dof, cam.data.dof.focus_distance, cam.data.dof.aperture_fstop = True, 6.3, 5.6
scene.render.resolution_x, scene.render.resolution_y = WIDTH, WIDTH * 9 // 16


# ---- lights, in four groups ------------------------------------------------------------------------------------------
view = scene.view_layers[0]
for g in ('house', 'ring', 'red', 'gold'):
    view.lightgroups.add(name=g)


def light(group, kind, at, to, power, colour, size=0.2, spread=None, blend=0.5, parent=None):
    d = bpy.data.lights.new(group, kind)
    d.energy, d.color = power, colour
    if kind == 'AREA':
        d.shape, d.size, d.size_y = 'RECTANGLE', *(size if isinstance(size, tuple) else (size, size))
        if spread:
            d.spread = math.radians(spread)
    else:
        d.shadow_soft_size = size
    if kind == 'SPOT':
        d.spot_size, d.spot_blend = math.radians(spread), blend
    o = bpy.data.objects.new(group, d)
    col.objects.link(o)
    o.location, o.parent = at, parent
    o.rotation_euler = (V(to) - V(at)).to_track_quat('-Z', 'Y').to_euler()
    o.lightgroup = group
    return o


moon = (0.36, 0.55, 1.0)
for x0, x1 in WINDOWS:                                    # moonlight through the windows
    light('house', 'AREA', ((x0 + x1) / 2, YB + 0.9, 6.5), ((x0 + x1) / 2 - 0.4, 2, 0), 420, moon, (x1 - x0, 1.6))
SKY = material('sky', (0, 0, 0))
b = SKY.node_tree.nodes['Principled BSDF']
b.inputs['Emission Color'].default_value, b.inputs['Emission Strength'].default_value = (0.10, 0.20, 0.55, 1), 0.7
sky = quad('sky', (XL, YB + 2.2, 4), (XR, YB + 2.2, 4), (XR, YB + 2.2, 9), (XL, YB + 2.2, 9), SKY)
sky.lightgroup = 'house'
light('house', 'AREA', (-3.5, -10.5, 6.0), (0, 0, 1), 130, (0.55, 0.72, 1.0), (4, 1.5))         # a street lamp behind us
light('house', 'POINT', (XL + 1.2, 6.5, 3.6), (0, 0, 0), 60, (0.45, 0.85, 0.75), 0.12)            # a sick green tube at the back

light('ring', 'AREA', (0, 0, -0.35), (0, 0, -4), 620, (1.0, 0.93, 0.84), 1.7, 150, parent=RIG)   # white, straight down
light('ring', 'SPOT', (1.5, -8.6, 6.6), (3.0, -2.8, 2.0), 1500, (1.0, 0.9, 0.78), 0.12, 58, 0.8)      # key light on the near side
light('ring', 'AREA', (0.4, -7.6, 3.3), (2.0, -3.4, 2.1), 45, (1.0, 0.9, 0.76), (1.6, 0.9))              # something for the gold to reflect

for at, aim in BANNER_LAMPS:
    light('ring', 'SPOT', at, at + aim, 17, (1.0, 0.84, 0.62), 0.03, 100, 0.9)

for x in (1.2, 5.4, 9.2):                                 # red along the foot of the back wall, and from both sides
    light('red', 'SPOT', (x, YB - 1.7, 0.25), (x + 0.2, YB, 3.4), 760, (1.0, 0.06, 0.05), 0.12, 105, 0.9)
light('red', 'SPOT', (-4.0, 3.6, 5.8), (3.2, 0.6, 1.4), 2300, (1.0, 0.05, 0.05), 0.12, 62, 0.7)
light('red', 'SPOT', (11.8, 2.6, 5.8), (3.6, 0.2, 1.4), 2300, (1.0, 0.07, 0.04), 0.12, 62, 0.7)
light('red', 'AREA', (-8.9, -1.0, 3.2), (-9.5, 3.0, 2.0), 160, (1.0, 0.06, 0.06), (0.3, 2.5))

for at, aim in lamps:                                    # the 24 lamps, all in one group
    light('gold', 'SPOT', at + aim * 0.02, at + aim, 2600, (1.0, 0.60, 0.20), 0.07, 46, 0.8, RIG)

# ---- where things are in the picture, for the launcher (0 to 1, from the top left) -----------------------------------
bpy.context.view_layer.update()


def seen(p):
    c = world_to_camera_view(scene, cam, p)
    return c.x, 1.0 - c.y


with open(os.path.join(OUT, 'arena.txt'), 'w') as f:
    f.write('# Written by src/arena.py. Places in the picture, 0 to 1 from the top left.\n')
    f.write('# poster: its corners, from the top left clockwise. lamp: the glass, a point its light falls on, its size.\n')
    f.write('poster ' + ' '.join('%.5f %.5f' % seen(PQ[i]) for i in (3, 2, 1, 0)) + '\n')
    m = RIG.matrix_world
    for at, aim in lamps:
        a = m @ at
        hit = a + (m.to_3x3() @ aim) * ((a.z - MAT_Z) / -aim.z)
        size = 0.092 / (a - cam.location).length * cam.data.lens / 36
        f.write('lamp ' + ' '.join('%.5f' % v for v in (*seen(a), *seen(hit), size)) + '\n')

if SAMPLES == 0:                                          # only the places were wanted
    sys.exit()

# ---- render ----------------------------------------------------------------------------------------------------------
scene.render.engine = 'CYCLES'
c = scene.cycles
c.device, c.samples, c.use_adaptive_sampling, c.adaptive_threshold = 'CPU', SAMPLES, True, 0.02
c.max_bounces, c.diffuse_bounces, c.glossy_bounces, c.use_denoising = 6, 3, 3, False
c.sample_clamp_indirect, c.caustics_reflective, c.caustics_refractive, c.blur_glossy = 4.0, False, False, 0.6
view.use_pass_combined = True
view.cycles.denoising_store_passes = True
r = scene.render
r.image_settings.media_type = 'MULTI_LAYER_IMAGE'
r.image_settings.file_format = 'OPEN_EXR_MULTILAYER'
r.image_settings.color_depth = '16'
r.filepath = os.path.join(OUT, 'arena.exr')
r.use_persistent_data = False
bpy.ops.render.render(write_still=True)
print('done')
