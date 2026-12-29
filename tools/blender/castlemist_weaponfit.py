# castlemist: GW2 weapons (rigid, on a holster or grip joint) placed onto your own avatar (Blender, background).
#   blender -b --factory-startup --python castlemist_weaponfit.py -- <her.fbx> <her body object> <body.glb>
#           <out.fbx> <out.blend> <name>=<weapon.glb>[@mirror] ...
# The inputs: `gw2dat_cli character-assemble --weapons stowed` (and --weapons hands) parts; <name> is "<Kind>
# <Place>" (Axe Hip, Greatsword Back, Torch Hand...): the Unity side (Castlemist > Avatar > Rebuild GW2 Weapons
# from Set FBX) pairs each "<Kind> Hand" with its stowed group. GW2's skeleton is posed onto hers (same scale fit
# as castlemist_bodyfit), each weapon baked where its joint puts it and weighted rigidly to her nearest bone.
# A weapon keeps ONE size and its handedness wherever it is put: GW2's holster joints carry their own scale (0.9)
# and some a mirror (-1), and those are left out (only the skeleton's own scale is kept), so a stowed weapon and
# the same weapon in hand are the same mesh moved, never scaled or mirrored. @mirror: an off-hand GW2 only grips
# right, mirrored into the left hand (its faces turned the right way out).
import bpy, bmesh, sys, os, math
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree


args = sys.argv[sys.argv.index('--') + 1:]
her_fbx, her_body_name, body_glb, out_fbx, out_blend = args[:5]
wanted = [a.split('=', 1) for a in args[5:]]
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene

def log(*a):
    print("FIT", *a, flush=True)

bpy.ops.import_scene.fbx(filepath=her_fbx)
her_objs = set(bpy.data.objects)
her_arm = next(o for o in her_objs if o.type == 'ARMATURE')
her_body = bpy.data.objects[her_body_name]

pieces, gw_body_objs, gw_arm = [], [], None
for name, f in [('body', body_glb)] + wanted:
    path = f.split('@')[0]
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in bpy.data.objects if o not in before]
    arm = next((o for o in new if o.type == 'ARMATURE'), None)
    meshes = [o for o in new if o.type == 'MESH' and not o.name.startswith('Icosphere')]
    if name == 'body':
        gw_arm = arm; gw_body_objs = meshes
    else:
        meshes = [m for m in meshes if 'Weapon' in m.name or 'Weapon' in (m.data.name or '')] or meshes
        for m in meshes:
            m['cm_piece'] = name; m['cm_mirror'] = f.endswith('@mirror')
            # the joint it rides (its one weighted group)
            gw = {}
            for v in m.data.vertices:
                for g in v.groups:
                    if g.weight > 0: gw[m.vertex_groups[g.group].name] = gw.get(m.vertex_groups[g.group].name, 0) + g.weight
            m['cm_joint'] = max(gw, key=gw.get) if gw else ''
        pieces += meshes
        for o in new:
            if o not in meshes and o.type == 'MESH': bpy.data.objects.remove(o)
log("pieces", [(o.name, o['cm_piece'], o['cm_joint'], len(o.data.vertices)) for o in pieces])
# every GW2 mesh onto the body's armature (same joint names)
for o in gw_body_objs + pieces:
    for md in o.modifiers:
        if md.type == 'ARMATURE':
            md.object = gw_arm
    w = o.matrix_world.copy()
    o.parent = gw_arm
    o.matrix_world = w
for o in list(bpy.data.objects):
    if o.type == 'ARMATURE' and o is not gw_arm and o is not her_arm:
        bpy.data.objects.remove(o)

# --- joint map ---------------------------------------------------------------
def side_map(gs, hs, hl):
    m = {
        'Clavicle' + gs: hs + ' Shoulder', 'Shoulder' + gs: hs + ' Arm', 'Elbow' + gs: hs + ' Elbow',
        'Wrist' + gs: hs + ' Wrist', 'Hip' + gs: hs + ' Leg', 'Knee' + gs: hs + ' Knee',
        'Ankle' + gs: hs + ' Foot', 'Ball' + gs: hs + ' Toe',
    }
    for g, h in (('Thumb', 'thumb'), ('Index', 'index'), ('Middle', 'middle'), ('Ring', 'ring'), ('Pinky', 'pinky')):
        for i in (1, 2, 3):
            m['%s%s%02d' % (g, gs, i)] = '%s.%s.%d' % (h, hl, i)
    return m

def joint_map(swap):
    m = {'Pelvis': 'Hip', 'Spine01': 'Spine', 'Spine03': 'Chest', 'Neck01': 'Neck', 'Head': 'Head'}
    m.update(side_map('L', 'Right' if swap else 'Left', 'r' if swap else 'l'))
    m.update(side_map('R', 'Left' if swap else 'Right', 'l' if swap else 'r'))
    return {'bone:' + k: v for k, v in m.items()}

# aim: the joint a bone points at
AIM = {'Pelvis': 'Spine01', 'Spine01': 'Spine03', 'Spine03': 'Neck01', 'Neck01': 'Head'}
for s in 'LR':
    AIM.update({'Clavicle' + s: 'Shoulder' + s, 'Shoulder' + s: 'Elbow' + s, 'Elbow' + s: 'Wrist' + s,
                'Wrist' + s: 'Middle%s01' % s, 'Hip' + s: 'Knee' + s, 'Knee' + s: 'Ankle' + s, 'Ankle' + s: 'Ball' + s})
    for g in ('Thumb', 'Index', 'Middle', 'Ring', 'Pinky'):
        AIM['%s%s01' % (g, s)] = '%s%s02' % (g, s)
        AIM['%s%s02' % (g, s)] = '%s%s03' % (g, s)
AIM = {'bone:' + k: 'bone:' + v for k, v in AIM.items()}

def her_head(name):
    return her_arm.matrix_world @ her_arm.data.bones[name].head_local
def her_tail(name):
    return her_arm.matrix_world @ her_arm.data.bones[name].tail_local

bpy.context.view_layer.update()
def gw_head(name):
    return gw_arm.matrix_world @ gw_arm.pose.bones[name].head

# --- scale + place ---------------------------------------------------------
gw_h = gw_head('bone:Head').z - gw_head('bone:AnkleL').z
her_h = her_head('Head').z - her_head('Left Foot').z
s = her_h / gw_h
gw_arm.scale = gw_arm.scale * s  # on top of the import's inch -> metre scale
bpy.context.view_layer.update()
gw_arm.location += her_head('Hip') - gw_head('bone:Pelvis')
bpy.context.view_layer.update()
swap = (gw_head('bone:ShoulderL').x > 0) != (her_head('Left Arm').x > 0)
JM = joint_map(swap)
log("scale", round(s, 4), "swap L/R", swap)

def evb(tag):
    dgx = bpy.context.evaluated_depsgraph_get()
    lo = Vector((1e9,)*3); hi = Vector((-1e9,)*3)
    for o in gw_body_objs[:1]:
        eo = o.evaluated_get(dgx); me = eo.to_mesh()
        for v in me.vertices:
            w = o.matrix_world @ v.co
            lo = Vector(map(min, lo, w)); hi = Vector(map(max, hi, w))
        eo.to_mesh_clear()
    log(tag, "gw body0 bounds", tuple(round(x,3) for x in lo), tuple(round(x,3) for x in hi), "obj scale", tuple(round(x,3) for x in gw_body_objs[0].matrix_world.to_scale()))
evb("before pose")
# --- pose the GW2 skeleton onto hers, parent first ---------------------------
def depth(pb):
    d = 0
    while pb.parent:
        pb = pb.parent; d += 1
    return d
order = sorted([gw_arm.pose.bones[n] for n in JM if n in gw_arm.pose.bones], key=depth)
inv = gw_arm.matrix_world.inverted()
for pb in order:
    target = her_head(JM[pb.name])
    M = gw_arm.matrix_world @ pb.matrix
    R = M.to_quaternion()
    aim = AIM.get(pb.name)
    if aim and aim in gw_arm.pose.bones and aim in JM:
        d_gw = gw_head(aim) - (gw_arm.matrix_world @ pb.head)
        d_her = her_head(JM[aim]) - target
        if d_gw.length > 1e-6 and d_her.length > 1e-6:
            R = d_gw.rotation_difference(d_her) @ R
    elif pb.name in ('bone:Head',) or pb.name.endswith('03'):
        pass
    sc = M.to_scale()
    M2 = Matrix.Translation(target) @ R.to_matrix().to_4x4() @ Matrix.Diagonal(sc.to_4d())
    pb.matrix = inv @ M2
    bpy.context.view_layer.update()
evb("after pose")
log("bone scales", sorted(set(tuple(round(x,2) for x in pb.matrix.to_scale()) for pb in gw_arm.pose.bones))[:8])
err = max((gw_head(n) - her_head(JM[n])).length for n in JM if n in gw_arm.pose.bones)
log("joints placed, worst joint error", round(err, 5), "(her units; height", round(her_h, 4), ")")

# --- each weapon: posed, baked, rigid on her nearest mapped bone ---------------------
dg = bpy.context.evaluated_depsgraph_get()
her_x = her_head('Hip').x
out = []
for o in pieces:
    j = o['cm_joint']
    pb = gw_arm.pose.bones.get(j)
    while pb is not None and pb.name not in JM:
        pb = pb.parent
    bone = JM[pb.name] if pb is not None else 'Hip'
    if 'HolsterBack' in j: bone = 'Chest'  # not the clavicle: it lifts with the arm
    mirror = o['cm_mirror']
    if mirror:  # an off-hand only gripped right: mirror it into the left hand
        bone = bone.replace('Right', 'Left') if 'Right' in bone else bone.replace('Left', 'Right')
    eo = o.evaluated_get(dg)
    me = bpy.data.meshes.new_from_object(eo, preserve_all_data_layers=True, depsgraph=dg)
    me.transform(o.matrix_world)
    # the joint's frame without its own scale or mirror: its position and rotation at the skeleton's scale
    jb = gw_arm.pose.bones.get(j)
    if jb is not None:
        Mj = gw_arm.matrix_world @ jb.matrix
        M3 = Mj.to_3x3()
        if M3.determinant() < 0:
            M3 = M3 @ Matrix.Diagonal((-1, -1, -1))   # GW2's mirrored holsters scale by -1 on every axis
        a = gw_arm.matrix_world.to_scale().x
        C = Matrix.Translation(Mj.translation) @ (M3.normalized() * a).to_4x4()
        k = Mj.to_3x3().to_scale()
        if max(abs(abs(x) - a) for x in k) > 1e-4 * a or Mj.to_3x3().determinant() < 0:
            log("joint", j, "scale", tuple(round(x / a, 3) for x in k), "det", round(Mj.to_3x3().determinant() / a ** 3, 3), "-> left out")
        me.transform(C @ Mj.inverted())
    if mirror:
        # Mirroring turns custom normals the wrong way: kept per face and vertex, and set again after it.
        own = {(f.index, me.loops[i].vertex_index): me.corner_normals[i].vector.copy() for f in me.polygons for i in f.loop_indices}
        me.transform(Matrix.Translation((her_x, 0, 0)) @ Matrix.Diagonal((-1, 1, 1, 1)) @ Matrix.Translation((-her_x, 0, 0)))
        me.flip_normals()
        own = [own[f.index, me.loops[i].vertex_index] for f in me.polygons for i in f.loop_indices]
        me.normals_split_custom_set([(-n.x, n.y, n.z) for n in own])
    nob = bpy.data.objects.new(o['cm_piece'] + '|' + o.name, me)
    scene.collection.objects.link(nob)
    nob.vertex_groups.clear()
    vg = nob.vertex_groups.new(name=bone)
    vg.add(range(len(me.vertices)), 1.0, 'REPLACE')
    nob.parent = her_arm
    nob.matrix_parent_inverse = her_arm.matrix_world.inverted()
    am = nob.modifiers.new('Armature', 'ARMATURE'); am.object = her_arm
    out.append(nob)
    lo = [min(v.co[i] for v in me.vertices) for i in range(3)]; hi = [max(v.co[i] for v in me.vertices) for i in range(3)]
    log("weapon", nob.name, "from", j, "->", bone, "mirror", mirror, "bounds", [round(x, 3) for x in lo], [round(x, 3) for x in hi])
for o in gw_body_objs + pieces + [gw_arm]:
    bpy.data.objects.remove(o)
for o in list(bpy.data.objects):
    if o.type == 'ARMATURE' and o is not her_arm:
        bpy.data.objects.remove(o)

bpy.ops.wm.save_as_mainfile(filepath=out_blend)
for ob in bpy.data.objects:
    ob.select_set(ob is her_arm or ob in out)
bpy.context.view_layer.objects.active = her_arm
bpy.ops.export_scene.fbx(filepath=out_fbx, use_selection=True, object_types={'ARMATURE', 'MESH'},
                         add_leaf_bones=False, bake_anim=False, path_mode='STRIP', mesh_smooth_type='FACE')
log("wrote", out_fbx, "and", out_blend)
