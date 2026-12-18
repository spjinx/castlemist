# castlemist: a GW2 character reshaped to your own avatar's proportions, modular (Blender, background).
#
#   blender -b --factory-startup --python castlemist_bodyprofile.py -- --model <character-vrchat .glb>
#           --avatar <your avatar .fbx> --out <dir> [--avatar-body <mesh>] [--bake <name>=<image> ...]
#           [--bake-size 2048] [--subdivide 1] [--keep-undergarments] [--mirror-face] [--neutral-face] [--face-from-avatar]
#
# --model is a `gw2dat_cli character-vrchat` export (the .glb beside its .fbx): GW2's body, head, hair
# and look on GW2's skeleton with Unity humanoid bone names, face keys and visemes, each armor piece
# its own mesh. --avatar is the avatar whose proportions the character takes (TestSubdiv.fbx): its
# armature's joints and its body's surface. The result keeps GW2's skeleton (humanoid names, so
# Unity's Humanoid rig maps it and the GW2 animations retarget onto it) with its rest pose moved onto
# the avatar's joints, and:
#   body     GW2's body parts, hair, beard and undergarments joined into ONE object; below the neck moved
#            onto the avatar's body surface, the head as GW2 has it (face keys and visemes intact);
#            every shape key carried through; a "UVDiscard" UV map (UV1) that puts each vertex in a
#            Poiyomi UV Tile Discard tile by body region; optionally subdivided (--subdivide)
#   pieces   each armor piece fitted onto the reshaped body (pose, the drape across the bust, edge
#            splits, the GW2 body's displacement carried to the armor, clearance, normals), on its own
#            GW2 weights (cloth bones kept)
#   textures none needed when the avatar's body textures share GW2's atlas layout (a NinjaRipper rip
#            of the character does: GW2's runtime atlas, which castlemist's BodyAtlas reproduces) --
#            the avatar's own maps go straight onto the new body's UV0. For an avatar laid out
#            otherwise, each --bake name=image is projected from the avatar's body onto the new body's
#            UVs (Cycles, selected to active): colour maps by their emission, a normal map (name
#            ending "normal" / "bump") by a normal bake. UNPROVEN: on a layered avatar mesh (body,
#            undergarments and petals in one object) the rays find inner layers and leave patches
# Output (--out): <model>_body.fbx, pieces/<Piece>.fbx (each with the armature), Textures/ (the
# pieces' maps, the baked maps), outfit.json (as castlemist_bodyfit.py's: regions, rules, pieces),
# <model>_profile.blend. Scales applied (FBX "Apply Scalings: All"), the avatar's units.
import bpy, bmesh, sys, os, math, json, re, mathutils
import mathutils.kdtree
import mathutils.geometry
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree


def args():
    a = sys.argv[sys.argv.index('--') + 1:]
    out = {'bake': []}
    i = 0
    while i < len(a):
        k = a[i]
        if k == '--bake':
            out['bake'].append(a[i + 1]); i += 2
        elif k.startswith('--') and i + 1 < len(a) and not a[i + 1].startswith('--'):
            out[k[2:]] = a[i + 1]; i += 2
        else:
            out[k[2:]] = True; i += 1
    return out


A = args()
model_glb, avatar_fbx, out_dir = A.get('model'), A.get('avatar'), A.get('out')
if not (model_glb and avatar_fbx and out_dir):
    raise SystemExit("usage: --model <glb> --avatar <fbx> --out <dir> [--avatar-body <mesh>] [--bake name=image] [--subdivide N]")
bake_size = int(A.get('bake-size', 2048))
subdivide = int(A.get('subdivide', 0))
os.makedirs(os.path.join(out_dir, 'pieces'), exist_ok=True)
os.makedirs(os.path.join(out_dir, 'Textures'), exist_ok=True)


def log(*a):
    print("PROFILE", *a, flush=True)


bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
upd = bpy.context.view_layer.update

# --- the avatar (proportions + texture source) --------------------------------------------------
bpy.ops.import_scene.fbx(filepath=avatar_fbx)
her_objs = set(bpy.data.objects)
her_arm = next(o for o in her_objs if o.type == 'ARMATURE')
if A.get('avatar-body'):
    her_body = bpy.data.objects[A['avatar-body']]
else:
    her_body = max((o for o in her_objs if o.type == 'MESH' and o.name.startswith('Body')), key=lambda o: len(o.data.vertices))
for o in her_objs:
    if o.type == 'MESH' and o is not her_body:
        o.hide_render = True
log("avatar", her_arm.name, "body", her_body.name, len(her_body.data.vertices), "verts")

# --- the GW2 character ------------------------------------------------------------------------------
before = set(bpy.data.objects)
bpy.ops.import_scene.gltf(filepath=model_glb)
new = [o for o in bpy.data.objects if o not in before]
gw_arm = next(o for o in new if o.type == 'ARMATURE')
gw_meshes = [o for o in new if o.type == 'MESH' and not o.name.startswith('Icosphere')]
for o in new:
    if o.type == 'MESH' and o.name.startswith('Icosphere'):
        bpy.data.objects.remove(o)
# GW2's undergarments are left out unless asked for (--keep-undergarments): an avatar textured from
# a rip has no underwear painted where castlemist's undergarment UVs point (the petals, on Musa's)
BODY_PARTS = ('Body', 'Hair', 'Beard') + (('Undergarments',) if A.get('keep-undergarments') else ())
for o in [o for o in gw_meshes if re.sub(r'_\d+$', '', re.sub(r'\.\d+$', '', o.name)) == 'Undergarments' and 'Undergarments' not in BODY_PARTS]:
    gw_meshes.remove(o); bpy.data.objects.remove(o)
def kind(o):   # "Coat_5" / "Coat_5.001" -> "Coat"
    return re.sub(r'_\d+$', '', re.sub(r'\.\d+$', '', o.name))
body_objs = [o for o in gw_meshes if kind(o) in BODY_PARTS]
pieces = [o for o in gw_meshes if kind(o) not in BODY_PARTS]
log("character: body", [o.name for o in body_objs], "pieces", sorted(set(kind(o) for o in pieces)))

# --- joints: GW2 humanoid names -> the avatar's -----------------------------------------------------
def joint_map(swap):
    m = {'Hips': 'Hip', 'Spine': 'Spine', 'Chest': 'Chest', 'Neck': 'Neck', 'Head': 'Head'}
    for gs, hs, hl in (('Left', 'Right' if swap else 'Left', 'r' if swap else 'l'), ('Right', 'Left' if swap else 'Right', 'l' if swap else 'r')):
        m.update({gs + 'Shoulder': hs + ' Shoulder', gs + 'UpperArm': hs + ' Arm', gs + 'LowerArm': hs + ' Elbow',
                  gs + 'Hand': hs + ' Wrist', gs + 'UpperLeg': hs + ' Leg', gs + 'LowerLeg': hs + ' Knee',
                  gs + 'Foot': hs + ' Foot', gs + 'Toes': hs + ' Toe'})
        for g, h in (('Thumb', 'thumb'), ('Index', 'index'), ('Middle', 'middle'), ('Ring', 'ring'), ('Little', 'pinky')):
            for i, seg in enumerate(('Proximal', 'Intermediate', 'Distal'), 1):
                m[gs + g + seg] = '%s.%s.%d' % (h, hl, i)
    return {k: v for k, v in m.items() if k in gw_arm.data.bones and v in her_arm.data.bones}

AIM = {'Hips': 'Spine', 'Spine': 'Chest', 'Chest': 'Neck', 'Neck': 'Head'}
for s_ in ('Left', 'Right'):
    AIM.update({s_ + 'Shoulder': s_ + 'UpperArm', s_ + 'UpperArm': s_ + 'LowerArm', s_ + 'LowerArm': s_ + 'Hand',
                s_ + 'Hand': s_ + 'MiddleProximal', s_ + 'UpperLeg': s_ + 'LowerLeg', s_ + 'LowerLeg': s_ + 'Foot', s_ + 'Foot': s_ + 'Toes'})
    for g in ('Thumb', 'Index', 'Middle', 'Ring', 'Little'):
        AIM[s_ + g + 'Proximal'] = s_ + g + 'Intermediate'
        AIM[s_ + g + 'Intermediate'] = s_ + g + 'Distal'

def her_head(n):
    return her_arm.matrix_world @ her_arm.data.bones[n].head_local
def gw_head(n):
    return gw_arm.matrix_world @ gw_arm.pose.bones[n].head

upd()
gw_h = gw_head('Head').z - gw_head('LeftFoot').z
her_h = her_head('Head').z - her_head('Left Foot').z
s = her_h / gw_h
gw_arm.scale = gw_arm.scale * s
upd()
gw_arm.location += her_head('Hip') - gw_head('Hips')
upd()
swap = (gw_head('LeftUpperArm').x > 0) != (her_head('Left Arm').x > 0)
JM = joint_map(swap)
log("scale", round(s, 4), "mapped joints", len(JM), "swap", swap)

def depth(pb):
    d = 0
    while pb.parent:
        pb = pb.parent; d += 1
    return d
inv = gw_arm.matrix_world.inverted()
for pb in sorted([gw_arm.pose.bones[n] for n in JM], key=depth):
    target = her_head(JM[pb.name])
    M = gw_arm.matrix_world @ pb.matrix
    R = M.to_quaternion()
    aim = AIM.get(pb.name)
    if aim and aim in JM:
        d_gw = gw_head(aim) - (gw_arm.matrix_world @ pb.head)
        d_her = her_head(JM[aim]) - target
        if d_gw.length > 1e-6 and d_her.length > 1e-6:
            R = d_gw.rotation_difference(d_her) @ R
    pb.matrix = inv @ (Matrix.Translation(target) @ R.to_matrix().to_4x4() @ Matrix.Diagonal(M.to_scale().to_4d()))
    upd()
err = max((gw_head(n) - her_head(JM[n])).length for n in JM)
log("joints placed, worst", round(err, 5))

# --- her surfaces: the real one (the body) and the drape (the armor) ----------------------------
def world_bm(o):
    bm = bmesh.new()
    eo = o.evaluated_get(bpy.context.evaluated_depsgraph_get())
    bm.from_mesh(eo.to_mesh()); eo.to_mesh_clear()
    bm.transform(o.matrix_world)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    bm.verts.ensure_lookup_table(); bm.faces.ensure_lookup_table(); bm.normal_update()
    return bm
real_bm = world_bm(her_body)
real_bvh = BVHTree.FromBMesh(real_bm)
drape_bm = real_bm.copy()
drape_bm.verts.ensure_lookup_table(); drape_bm.faces.ensure_lookup_table()
bust_groups = [g.index for g in her_body.vertex_groups if g.name in ('Boob.l', 'Boob.r')]
mask = [0.0] * len(drape_bm.verts)
for v in her_body.data.vertices:
    w = sum(g.weight for g in v.groups if g.group in bust_groups)
    if v.index < len(mask): mask[v.index] = min(1.0, w * 3.0)
nbs = [[e.other_vert(v).index for e in v.link_edges] for v in drape_bm.verts]
for k in range(14):
    mask = [max([mask[i]] + [mask[j] * 0.85 for j in nbs[i]]) for i in range(len(mask))]
R = her_h * 0.04
for it in range(5):
    drape_bm.normal_update()
    cos = [v.co.copy() for v in drape_bm.verts]
    kd = mathutils.kdtree.KDTree(len(cos))
    for i, c in enumerate(cos): kd.insert(c, i)
    kd.balance()
    for v in drape_bm.verts:
        w = mask[v.index]
        if w <= 0.01: continue
        acc, tw = Vector(), 0.0
        for co, j, d in kd.find_range(cos[v.index], R):
            k_ = 1.0 - d / R; acc += co * k_; tw += k_
        out = (acc / tw - cos[v.index]).dot(v.normal)
        if out > 0: v.co = cos[v.index] + v.normal * out * w
drape_bm.normal_update()
drape_bvh = BVHTree.FromBMesh(drape_bm)

# --- the bust: GW2's Breasts bone grown until GW2's bust meets hers ------------------------------
body_main = next(o for o in body_objs if kind(o) == 'Body')
pbB = gw_arm.pose.bones.get('Breasts')
if pbB is not None and body_main.vertex_groups.get('Breasts'):
    gi = body_main.vertex_groups['Breasts'].index
    idx = [v.index for v in body_main.data.vertices if any(g.group == gi and g.weight > 0.5 for g in v.groups)]
    base = pbB.scale.copy()
    def bust_gap():
        dgb = bpy.context.evaluated_depsgraph_get(); e = body_main.evaluated_get(dgb); me = e.to_mesh(); ds = []
        for i in idx:
            q = body_main.matrix_world @ me.vertices[i].co
            loc, nrm, fi, d = real_bvh.find_nearest(q)
            if loc is not None: ds.append((q - loc).dot(real_bm.faces[fi].normal))
        e.to_mesh_clear(); ds.sort()
        return ds[len(ds) // 2] if ds else 0.0
    best = (1e9, 1.0)
    for k in range(21):
        f = 1.0 + 0.08 * k
        pbB.scale = base * f; upd()
        g = bust_gap()
        if abs(g + her_h * 0.002) < best[0]: best = (abs(g + her_h * 0.002), f)
    pbB.scale = base * best[1]; upd()
    log("breasts bone x", round(best[1], 2))

# --- bake every GW2 mesh in this pose, shape keys carried (each key evaluated on its own) -----------
def bake(o):
    keys = o.data.shape_keys.key_blocks if o.data.shape_keys else []
    vals = [k.value for k in keys]
    for k in keys: k.value = 0.0
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg), preserve_all_data_layers=True, depsgraph=dg)
    me.transform(o.matrix_world)
    nob = bpy.data.objects.new(o.name, me)
    scene.collection.objects.link(nob)
    for vg in o.vertex_groups:
        nob.vertex_groups.new(name=vg.name)
    # vertex groups: copy the weights (new_from_object keeps the deform layer, the names are re-made)
    for v in o.data.vertices:
        for g in v.groups:
            nob.vertex_groups[g.group].add([v.index], g.weight, 'REPLACE')
    if keys:
        nob.shape_key_add(name='Basis', from_mix=False)
        basis = [v.co.copy() for v in me.vertices]
        for k, kb in enumerate(keys):
            if k == 0: continue
            kb.value = 1.0
            dg = bpy.context.evaluated_depsgraph_get()
            ev = o.evaluated_get(dg).to_mesh()
            nk = nob.shape_key_add(name=kb.name, from_mix=False)
            W = o.matrix_world
            for i, v in enumerate(ev.vertices):
                nk.data[i].co = W @ v.co
            o.evaluated_get(dg).to_mesh_clear()
            kb.value = 0.0
            nk.value = vals[k]
    for slot in o.material_slots:
        pass
    return nob
baked_body = [bake(o) for o in body_objs]
baked_pieces = [bake(o) for o in pieces]
gw_body_pose = world_bm(next(b for b in baked_body if kind(b) == 'Body'))   # GW2's body as posed, for the armor field
for o in body_objs + pieces:
    bpy.data.objects.remove(o)
log("baked", len(baked_body), "body meshes,", len(baked_pieces), "pieces (shape keys kept)")

# --- the body onto her surface below the neck --------------------------------------------------------
HEAD_BONES = set()
def collect(b):
    HEAD_BONES.add(b.name)
    for c in b.children: collect(c)
collect(gw_arm.data.bones['Head'])
FACE_FROM_AVATAR = bool(A.get('face-from-avatar'))
def head_weight(o, v):   # how much of a vertex the head moves (1 inside the head, 0 below the neck)
    w_head = sum(g.weight for g in v.groups if o.vertex_groups[g.group].name in HEAD_BONES)
    w_neck = sum(g.weight for g in v.groups if o.vertex_groups[g.group].name == 'Neck')
    return min(1.0, w_head + 0.5 * w_neck)
def keep_weight(o, v):   # 1: stays GW2's (head), 0: moves onto her (everything, with --face-from-avatar)
    if FACE_FROM_AVATAR: return 0.0
    w_head = sum(g.weight for g in v.groups if o.vertex_groups[g.group].name in HEAD_BONES)
    w_neck = sum(g.weight for g in v.groups if o.vertex_groups[g.group].name == 'Neck')
    return min(1.0, w_head + 0.5 * w_neck)

def field_to(bm_src, bvh_dst, bm_dst, far):
    D, raw = [], []
    for v in bm_src.verts:
        n = v.normal; best = None
        for dirn in (n, -n):
            hit = bvh_dst.ray_cast(v.co, dirn, far)
            if hit[0] is not None and hit[1].dot(n) > 0.2 and (best is None or hit[3] < best[3]): best = hit
        if best is not None: D.append(best[0] - v.co)
        else:
            loc, nrm, fi, dist = bvh_dst.find_nearest(v.co)
            D.append((loc - v.co) if loc is not None and dist < far * 0.4 else Vector())
    raw = list(D)
    for it in range(6):
        D2 = []
        for v in bm_src.verts:
            acc = D[v.index] * 2.0; n_ = 2.0
            for e in v.link_edges: acc += D[e.other_vert(v).index]; n_ += 1
            d = acc / n_
            out_raw = raw[v.index].dot(v.normal)
            if out_raw > 0:
                short = out_raw - d.dot(v.normal)
                if short > 0: d = d + v.normal * short
            D2.append(d)
        D = D2
    return D

# GW2's body comes in parts (chest, legs, hands, feet, head) with their vertices split again along
# UV seams: welded here (UVs live on the face corners, so the seams keep them; shape keys and weights
# go with the merged vertex), or the reshape below moves each copy on its own and opens the body up
for o in baked_body:
    bm = bmesh.new(); bm.from_mesh(o.data)
    n0 = len(bm.verts)
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=her_h * 2e-5)
    bm.to_mesh(o.data); bm.free(); o.data.update()
    log("welded", o.name, n0, "->", len(o.data.vertices), "verts")

if FACE_FROM_AVATAR or A.get('neutral-face'):
    # --neutral-face: GW2's face sliders (the "<slider>+ / -" keys castlemist sets to the saved look) at 0,
    # GW2's default face -- what a NinjaRipper rip holds (GW2 applies the sliders in its vertex shader,
    # after the buffers the ripper reads); with --face-from-avatar her face already is the look
    for o in baked_body:
        for kb in (o.data.shape_keys.key_blocks if o.data.shape_keys else []):
            if kb.name.endswith(('+', '-')): kb.value = 0.0
# The beard rides the head like the hair: the VRChat GLB joins it into Body (UV1 tile (3,3), see
# BEARD_TILE below), so mark its faces here, before the reshape, or the beard is pulled onto her skin
# (flattened onto her face with --face-from-avatar) and pushes the coat out to clear it.
BEARD_TILE = (3, 3)
def beard_face_mask(o):
    me = o.data
    if kind(o) == 'Beard': return [1] * len(me.polygons)
    uv1 = me.uv_layers[1] if kind(o) == 'Body' and len(me.uv_layers) > 1 else None
    if uv1 is None: return [0] * len(me.polygons)
    col, row = BEARD_TILE
    return [int(all(col <= uv1.data[i].uv.x < col + 1 and row <= uv1.data[i].uv.y < row + 1
                    for i in p.loop_indices)) for p in me.polygons]
beard_mask = {o.name: beard_face_mask(o) for o in baked_body}
def beard_verts_of(o):
    m = beard_mask[o.name]
    return {i for p in o.data.polygons if m[p.index] for i in p.vertices}

moved = 0
for o in baked_body:
    if kind(o) == 'Hair':
        continue
    skip = beard_verts_of(o)
    bm = bmesh.new(); bm.from_mesh(o.data); bm.verts.ensure_lookup_table(); bm.normal_update()
    D = field_to(bm, real_bvh, real_bm, her_h * 0.15)
    keys = o.data.shape_keys.key_blocks if o.data.shape_keys else None
    for v in o.data.vertices:
        if v.index in skip: continue
        w = 1.0 - keep_weight(o, v)
        if w <= 0: continue
        d = D[v.index] * w
        v.co += d
        if keys:
            for kb in keys: kb.data[v.index].co += d
        moved += 1
    bm.free()
log("body reshaped onto the avatar:", moved, "verts (the head kept)")

# the reshaped body, for the armor's clearance and the bake's cage
new_body_bm = bmesh.new()
for o in baked_body:
    if kind(o) == 'Hair': continue
    bm_o = bmesh.new(); bm_o.from_mesh(o.data); bm_o.faces.ensure_lookup_table()
    m = beard_mask[o.name]
    if any(m):   # the beard is no surface the armor must clear
        bmesh.ops.delete(bm_o, geom=[f for f in bm_o.faces if m[f.index]], context='FACES')
    tmp = bpy.data.meshes.new('cm_clear_tmp'); bm_o.to_mesh(tmp); bm_o.free()
    new_body_bm.from_mesh(tmp); bpy.data.meshes.remove(tmp)
bmesh.ops.triangulate(new_body_bm, faces=new_body_bm.faces[:]); new_body_bm.verts.ensure_lookup_table(); new_body_bm.faces.ensure_lookup_table(); new_body_bm.normal_update()
new_body_bvh = BVHTree.FromBMesh(new_body_bm)

# --- the armor: split, the GW2 body's move onto the drape carried to it, clearance, normals ------------
def bary(p, f):
    a, b, c = (v.co for v in f.verts)
    v0, v1, v2 = b - a, c - a, p - a
    d00, d01, d11, d20, d21 = v0.dot(v0), v0.dot(v1), v1.dot(v1), v2.dot(v0), v2.dot(v1)
    den = d00 * d11 - d01 * d01
    if abs(den) < 1e-20: return (1 / 3, 1 / 3, 1 / 3)
    vv = (d11 * d20 - d01 * d21) / den; ww = (d00 * d21 - d01 * d20) / den
    return (1 - vv - ww, vv, ww)
gw_body_pose.verts.ensure_lookup_table(); gw_body_pose.faces.ensure_lookup_table()
gw_pose_bvh = BVHTree.FromBMesh(gw_body_pose)
Darm = field_to(gw_body_pose, drape_bvh, drape_bm, her_h * 0.15)
SPLIT = ('Coat', 'Leggings', 'Shoulders', 'Gloves', 'Boots')
for o in baked_pieces:
    if kind(o) in SPLIT:
        bm = bmesh.new(); bm.from_mesh(o.data)
        long_ = [e for e in bm.edges if e.calc_length() > her_h * 0.012 and gw_pose_bvh.find_nearest((e.verts[0].co + e.verts[1].co) / 2)[3] < her_h * 0.05]
        if long_: bmesh.ops.subdivide_edges(bm, edges=long_, cuts=1, use_grid_fill=True)
        bm.to_mesh(o.data); bm.free()
    near0, near1 = her_h * 0.03, her_h * 0.12
    o['cm_start'] = [c for v in o.data.vertices for c in v.co]   # for the relax below
    for v in o.data.vertices:
        loc, nrm, fi, dist = gw_pose_bvh.find_nearest(v.co)
        if loc is None: continue
        f = gw_body_pose.faces[fi]; w = bary(loc, f)
        d = sum((Darm[vv.index] * wi for vv, wi in zip(f.verts, w)), Vector())
        k_ = 1.0 if dist <= near0 else max(0.0, 1.0 - (dist - near0) / (near1 - near0))
        v.co += d * k_
nb_n = [v.normal.copy() for v in new_body_bm.verts]
Rr = her_h * 0.035
for o in baked_pieces:
    if kind(o) not in ('Coat', 'Leggings', 'Shoulders'): continue
    g = her_h * (0.007 if kind(o) in ('Coat', 'Shoulders') else 0.004)
    me = o.data
    for it in range(2):
        abm = bmesh.new(); abm.from_mesh(me); bmesh.ops.triangulate(abm, faces=abm.faces[:]); abvh = BVHTree.FromBMesh(abm); abm.free()
        pokes = []
        for v in new_body_bm.verts:
            q, an, fi, d = abvh.find_nearest(v.co, her_h * 0.05)
            if q is None or an.dot(nb_n[v.index]) < 0.3: continue
            sd = (v.co - q).dot(an)
            if sd > -g: pokes.append((v.co.copy(), nb_n[v.index], sd + g))
        if not pokes: break
        kd = mathutils.kdtree.KDTree(len(me.vertices))
        for v in me.vertices: kd.insert(v.co, v.index)
        kd.balance()
        lift = {}
        for c, n, need in pokes:
            for co, i, d in kd.find_range(c, Rr):
                l = n * (need * (1.0 - d / Rr) ** 2)
                if i not in lift or l.length > lift[i].length: lift[i] = l
        for i, l in lift.items(): me.vertices[i].co += l
    log("clear", o.name, "left through", len(pokes))
# --- relax what the fit moved: the field, the splits and the lift leave folds and spikes where the
# low-poly GW2 panels bend most (under the bust, where the coat meets its belt). A Smooth weighted by
# how far each vertex moved irons them out and leaves the untouched detail as it was; one more
# clearance pass keeps the relaxed surface off her skin.
def clear_once(o, g):
    me = o.data
    abm = bmesh.new(); abm.from_mesh(me); bmesh.ops.triangulate(abm, faces=abm.faces[:]); abvh = BVHTree.FromBMesh(abm); abm.free()
    kd = mathutils.kdtree.KDTree(len(me.vertices))
    for v in me.vertices: kd.insert(v.co, v.index)
    kd.balance()
    lift = {}
    for v in new_body_bm.verts:
        q, an, fi, d = abvh.find_nearest(v.co, her_h * 0.05)
        if q is None or an.dot(nb_n[v.index]) < 0.3: continue
        sd = (v.co - q).dot(an)
        if sd > -g:
            for co, i, dd in kd.find_range(v.co, Rr):
                l = nb_n[v.index] * ((sd + g) * (1.0 - dd / Rr) ** 2)
                if i not in lift or l.length > lift[i].length: lift[i] = l
    for i, l in lift.items(): me.vertices[i].co += l
    return len(lift)
for o in baked_pieces:
    if kind(o) not in ('Coat', 'Leggings', 'Shoulders'): continue
    start = o.get('cm_start')
    if start is None: continue
    me = o.data
    n0 = len(start) // 3
    moved_by = [(me.vertices[i].co - Vector(start[i * 3:i * 3 + 3])).length if i < n0 else her_h * 0.01 for i in range(len(me.vertices))]
    top = max(moved_by) or 1.0
    # GW2 splits vertices along UV seams: the copies are welded for the relax (one point each, its
    # neighbours the union of theirs), so a seam can never open
    group = {}
    gid = []
    for v in me.vertices:
        key = (round(v.co.x, 5), round(v.co.y, 5), round(v.co.z, 5))
        gid.append(group.setdefault(key, len(group)))
    G = len(group)
    gco = [Vector() for _ in range(G)]; gn = [0] * G; gw = [0.0] * G
    for i, v in enumerate(me.vertices):
        gco[gid[i]] += v.co; gn[gid[i]] += 1; gw[gid[i]] = max(gw[gid[i]], min(1.0, moved_by[i] / (her_h * 0.015)))
    gco = [gco[g] / gn[g] for g in range(G)]
    gnb = [set() for _ in range(G)]
    for e in me.edges:
        a_, b_ = gid[e.vertices[0]], gid[e.vertices[1]]
        if a_ != b_: gnb[a_].add(b_); gnb[b_].add(a_)
    orig_g = [c.copy() for c in gco]
    for it in range(12):   # Laplacian relax, x the weight (the modifier cannot apply over shape keys)
        nxt = []
        for g_, c in enumerate(gco):
            if gw[g_] <= 0.02 or not gnb[g_]: nxt.append(c); continue
            avg = sum((gco[j] for j in gnb[g_]), Vector()) / len(gnb[g_])
            nxt.append(c + (avg - c) * 0.6 * gw[g_])
        gco = nxt
    orig = [v.co.copy() for v in me.vertices]
    cos = [orig[i] + (gco[gid[i]] - orig_g[gid[i]]) for i in range(len(orig))]
    keys = me.shape_keys.key_blocks if me.shape_keys else None
    for i, v in enumerate(me.vertices):
        d = cos[i] - orig[i]
        v.co = cos[i]
        if keys:
            for kb in keys: kb.data[i].co += d
    g = her_h * (0.007 if kind(o) in ('Coat', 'Shoulders') else 0.004)
    log("relax", o.name, "then lifted", clear_once(o, g))
for o in baked_pieces + baked_body:
    me = o.data
    if me.has_custom_normals:
        with bpy.context.temp_override(object=o, active_object=o, selected_objects=[o]):
            bpy.ops.mesh.customdata_custom_splitnormals_clear()
    me.shade_smooth(); me.set_sharp_from_angle(angle=math.radians(75))

# --- the new rest pose: GW2's skeleton on her joints -----------------------------------------------------
bpy.context.view_layer.objects.active = gw_arm
for ob in bpy.context.selected_objects: ob.select_set(False)
gw_arm.select_set(True)
bpy.ops.object.mode_set(mode='POSE')
bpy.ops.pose.armature_apply(selected=False)
bpy.ops.object.mode_set(mode='OBJECT')
with bpy.context.temp_override(object=gw_arm, active_object=gw_arm, selected_objects=[gw_arm], selected_editable_objects=[gw_arm]):
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
for o in baked_pieces + baked_body:
    o.parent = gw_arm
    o.matrix_parent_inverse = gw_arm.matrix_world.inverted()
    am = o.modifiers.new('Armature', 'ARMATURE'); am.object = gw_arm
log("rest pose applied")

# --- one body object ------------------------------------------------------------------------------
# The VRChat GLB joins the beard into Body, with UV1 tile (3,3) marking its faces.
# Also accept older GLBs that have a separate Beard object.
for b in baked_body:
    me = b.data
    beard = beard_mask[b.name]
    me.attributes.new('cm_beard', 'INT', 'FACE').data.foreach_set('value', beard)
    hair = [1] * len(me.polygons) if kind(b) == 'Hair' else beard
    me.attributes.new('cm_hair', 'INT', 'FACE').data.foreach_set('value', hair)
body = next(b for b in baked_body if kind(b) == 'Body')
others = [b for b in baked_body if b is not body]
if others:
    sel = [body] + others
    with bpy.context.temp_override(active_object=body, object=body, selected_objects=sel, selected_editable_objects=sel):
        bpy.ops.object.join()
body.name = body.data.name = 'Body'
log("body joined:", len(body.data.vertices), "verts,", len(body.data.shape_keys.key_blocks) if body.data.shape_keys else 0, "shape keys")

# --- --mirror-face: the face's texture mirrored left to right (Musa's rip carries her head mirrored, so
# the split of her face markings sits on her left). The geometry stays (mirroring it would tear the head
# from the neck): each face triangle takes its UVs from its mirror twin across the head's centre, which
# GW2's symmetric face mesh has. The hair and beard keep their own UVs.
if A.get('mirror-face'):
    me = body.data
    hair = [0] * len(me.polygons)
    me.attributes['cm_hair'].data.foreach_get('value', hair)
    head_x = gw_arm.matrix_world @ gw_arm.data.bones['Head'].head_local
    head_x = head_x.x
    face_polys = [p.index for p in me.polygons if not hair[p.index] and all(head_weight(body, me.vertices[i]) >= 0.99 for i in p.vertices)]
    # GW2's face is one symmetric unwrap (mirror twins sit mirrored around the island's centre line; the
    # ears and eyes share one island for both sides): the face island -- the largest UV island of the
    # face polygons -- is mirrored across its own centre, the shared islands left alone. Done in UV space,
    # not by finding twins in 3D: the posed head need not be square to any world axis.
    uvl = me.uv_layers[0]
    key = lambda li: (me.loops[li].vertex_index, round(uvl.data[li].uv.x, 5), round(uvl.data[li].uv.y, 5))
    owner = {}
    parent = list(range(len(face_polys)))
    def find(i):
        while parent[i] != i: parent[i] = parent[parent[i]]; i = parent[i]
        return i
    for n, pi in enumerate(face_polys):
        for li in me.polygons[pi].loop_indices:
            k = key(li)
            if k in owner: parent[find(n)] = find(owner[k])
            else: owner[k] = n
    islands = {}
    for n in range(len(face_polys)): islands.setdefault(find(n), []).append(face_polys[n])
    face_island = max(islands.values(), key=len)
    loops = [li for pi in face_island for li in me.polygons[pi].loop_indices]
    us = [uvl.data[li].uv.x for li in loops]
    centre = (min(us) + max(us)) / 2
    for li in loops:
        uvl.data[li].uv.x = 2 * centre - uvl.data[li].uv.x
    done = len(face_island)
    log("face mirrored: the face island,", done, "of", len(face_polys), "head polygons, across u =", round(centre, 4), "(", len(islands), "islands)")

if subdivide > 0:
    # subdivided with every shape key (the modifier cannot apply over keys: each key evaluated)
    md = body.modifiers.new('Subdivide', 'SUBSURF'); md.levels = md.render_levels = subdivide; md.uv_smooth = 'PRESERVE_BOUNDARIES'
    body.modifiers.move(len(body.modifiers) - 1, 0)
    arm_mod = body.modifiers['Armature']; arm_mod.show_viewport = False
    keys = body.data.shape_keys.key_blocks if body.data.shape_keys else []
    vals = [k.value for k in keys]
    for k in keys: k.value = 0.0
    dg = bpy.context.evaluated_depsgraph_get()
    me2 = bpy.data.meshes.new_from_object(body.evaluated_get(dg), preserve_all_data_layers=True, depsgraph=dg)
    key_cos = []
    for i, kb in enumerate(keys):
        if i == 0: continue
        kb.value = 1.0
        dg = bpy.context.evaluated_depsgraph_get(); ev = body.evaluated_get(dg).to_mesh()
        key_cos.append((kb.name, [v.co.copy() for v in ev.vertices], vals[i]))
        body.evaluated_get(dg).to_mesh_clear(); kb.value = 0.0
    old = body.data
    body.modifiers.remove(md); arm_mod.show_viewport = True
    body.data = me2
    body.shape_key_add(name='Basis', from_mix=False)
    for name, cos, val in key_cos:
        kb = body.shape_key_add(name=name, from_mix=False)
        for i, c in enumerate(cos): kb.data[i].co = c
        kb.value = val
    bpy.data.meshes.remove(old)
    log("subdivided x", subdivide, "->", len(body.data.vertices), "verts")

# --- regions on the body (humanoid bones), the UVDiscard map -----------------------------------------
REGIONS = [('head', 0, 0, None), ('chest', 1, 0, ('Chest', 'Shoulder', 'Breasts')), ('thighs', 2, 0, ('UpperLeg',)),
           ('hands', 3, 0, ('Hand', 'Thumb', 'Index', 'Middle', 'Ring', 'Little')), ('feet', 0, 1, ('Foot', 'Toes')),
           ('upperarms', 2, 1, ('UpperArm',)), ('forearms', 3, 1, ('LowerArm',)), ('shins', 0, 2, ('LowerLeg',)),
           ('belly', 1, 2, ('Spine',)), ('hips', 2, 2, ('Hips', 'Butt')), ('neck', 3, 2, ('Neck',))]
beard_faces = body.data.attributes['cm_beard'].data
beard_verts = {i for p in body.data.polygons if beard_faces[p.index].value for i in p.vertices}
beard_region = len(REGIONS)
if beard_verts:
    REGIONS.append(('beard', *BEARD_TILE, None))
def region_of(name):
    if name in HEAD_BONES and name != 'Neck': return 0
    for ri, (rn, c, r, pats) in enumerate(REGIONS):
        if pats and any(re.sub(r'^(Left|Right)', '', name).startswith(p) for p in pats): return ri
    return 0
gr = {g.index: region_of(g.name) for g in body.vertex_groups}
vreg = []
for v in body.data.vertices:
    acc = {}
    for g in v.groups:
        r = gr.get(g.group, 0); acc[r] = acc.get(r, 0.0) + g.weight
    vreg.append(max(acc, key=acc.get) if acc else 0)
coverage_regions = [beard_region if i in beard_verts else r for i, r in enumerate(vreg)]
counts = [coverage_regions.count(i) for i in range(len(REGIONS))]
uvl = body.data.uv_layers
disc = uvl.get('UVDiscard') or (uvl[1] if len(uvl) > 1 else uvl.new(name='UVDiscard'))
disc.name = 'UVDiscard'
for p in body.data.polygons:
    for i in p.loop_indices:
        region = beard_region if beard_faces[p.index].value else vreg[body.data.loops[i].vertex_index]
        _, c, r, _ = REGIONS[region]
        disc.data[i].uv = (c + 0.5, r + 0.5)
uv_index = [l.name for l in uvl].index('UVDiscard')
log("regions", {REGIONS[i][0]: counts[i] for i in range(len(REGIONS))}, "UVDiscard = UV", uv_index)

# --- textures: the avatar's maps projected onto the new body's UVs -----------------------------------------
baked_maps = {}
if A['bake']:
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = 1
    scene.cycles.device = 'CPU'
    her_mat = her_body.material_slots[0].material
    nt = her_mat.node_tree
    # a fresh output, made the active one (an imported material can carry several; Cycles bakes
    # through the active output only)
    for n in nt.nodes:
        if n.type == 'OUTPUT_MATERIAL': n.is_active_output = False
    out_node = nt.nodes.new('ShaderNodeOutputMaterial'); out_node.target = 'ALL'; out_node.is_active_output = True
    emit = nt.nodes.new('ShaderNodeEmission')
    her_uv = nt.nodes.new('ShaderNodeUVMap'); her_uv.uv_map = her_body.data.uv_layers[0].name
    # the target: the body's first UV map, one image per map
    tmat = bpy.data.materials.new('__bake_target'); tmat.use_nodes = True
    tnode = tmat.node_tree.nodes.new('ShaderNodeTexImage')
    tmat.node_tree.nodes.active = tnode
    saved_mats = [s.material for s in body.material_slots]
    # the character's own body maps (its BodyAtlas), to start each bake from
    gw2_map = {}
    for m in saved_mats:
        b_ = m and m.use_nodes and next((n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
        if not b_ or 'BodyAtlas' not in m.name: continue
        for key, sock in (('base', 'Base Color'), ('normal', 'Normal')):
            if b_.inputs[sock].is_linked:
                n_ = b_.inputs[sock].links[0].from_node
                if n_.type == 'NORMAL_MAP' and n_.inputs['Color'].is_linked: n_ = n_.inputs['Color'].links[0].from_node
                if n_.type == 'TEX_IMAGE' and n_.image: gw2_map[key] = n_.image
    log("bake starts from", {k: v.name for k, v in gw2_map.items()}, "body materials", [m.name for m in saved_mats if m])
    for s in body.material_slots: s.material = tmat
    body.data.uv_layers.active_index = 0
    body.data.uv_layers[0].active_render = True   # bake into the texture UVs, not UVDiscard
    her_body.data.uv_layers[0].active_render = True
    bake_obj = body
    # the body without its armature modifier's pose effect: it is at rest, as her body is
    for spec in A['bake']:
        name, path = spec.split('=', 1)
        img_src = bpy.data.images.load(path, check_existing=True)
        normal = name.lower().endswith(('normal', 'bump'))
        if normal: img_src.colorspace_settings.name = 'Non-Color'
        tex = nt.nodes.new('ShaderNodeTexImage'); tex.image = img_src
        nt.links.new(her_uv.outputs['UV'], tex.inputs['Vector'])
        saved_link = []
        if normal:
            nm = nt.nodes.new('ShaderNodeNormalMap'); nm.uv_map = her_uv.uv_map
            nt.links.new(tex.outputs['Color'], nm.inputs['Color'])
            bsdf = nt.nodes.new('ShaderNodeBsdfDiffuse')
            nt.links.new(nm.outputs['Normal'], bsdf.inputs['Normal'])
            nt.links.new(bsdf.outputs[0], out_node.inputs['Surface'])
        else:
            nt.links.new(tex.outputs['Color'], emit.inputs['Color'])
            nt.links.new(emit.outputs[0], out_node.inputs['Surface'])
        img = bpy.data.images.new('Baked ' + name, bake_size, bake_size, alpha=False, float_buffer=False)
        if normal: img.colorspace_settings.name = 'Non-Color'
        img.generated_color = (0.5, 0.5, 1.0, 1.0) if normal else (0, 0, 0, 1)
        # where no ray finds her (GW2's own hair, the inside of the mouth), keep the character's map:
        # the bake writes only the texels it hits
        start = gw2_map.get('normal' if normal else 'base' if name.lower() in ('base', 'basecolor', 'color', 'albedo') else '')
        if start is not None:
            src = start.copy(); src.scale(bake_size, bake_size)
            img.pixels[:] = src.pixels[:]
            bpy.data.images.remove(src)
        tnode.image = img
        for ob in bpy.data.objects: ob.select_set(False)
        her_body.hide_render = False; her_body.select_set(True); body.select_set(True)
        bpy.context.view_layer.objects.active = body
        bpy.ops.object.bake(type='NORMAL' if normal else 'EMIT', use_selected_to_active=True,
                            cage_extrusion=her_h * 0.05, max_ray_distance=her_h * 0.15, margin=8,
                            normal_space='TANGENT')
        fn = 'Body ' + re.sub(r'[^A-Za-z0-9_.-]+', '_', name) + '.png'
        img.filepath_raw = os.path.join(out_dir, 'Textures', fn); img.file_format = 'PNG'; img.save()
        baked_maps[name] = 'Textures/' + fn
        for fs, ts in saved_link: nt.links.new(fs, ts)
        nt.nodes.remove(tex)
        if normal: nt.nodes.remove(nm); nt.nodes.remove(bsdf)
        log("baked", name, "->", fn)
    for s, m in zip(body.material_slots, saved_mats): s.material = m
    bpy.data.materials.remove(tmat)

# --- coverage rules (as castlemist_bodyfit.py), files out ----------------------------------------------------
body_bm = world_bm(body)
pieces_by = {}
for o in baked_pieces: pieces_by.setdefault(kind(o), []).append(o)
NEVER_HIDE = ('Backpack',)
covered_by = {}
REACH = her_h * 0.12
for piece, objs in pieces_by.items():
    pbm = bmesh.new()
    for o in objs:
        e = o.evaluated_get(bpy.context.evaluated_depsgraph_get()); pbm.from_mesh(e.to_mesh()); e.to_mesh_clear()
    pbm.transform(objs[0].matrix_world)
    bmesh.ops.triangulate(pbm, faces=pbm.faces[:]); pbvh = BVHTree.FromBMesh(pbm); pbm.free()
    covered_by[piece] = {v.index for v in body_bm.verts if pbvh.ray_cast(v.co - v.normal * her_h * 0.02, v.normal, REACH)[0] is not None}
HIDE_AT = 0.85
names = sorted(p for p in pieces_by if p not in NEVER_HIDE)
rules = []
for ri in range(1, len(REGIONS)):
    rv = [i for i, r in enumerate(coverage_regions) if r == ri]
    if not rv: continue
    frac = lambda ps: sum(1 for i in rv if any(i in covered_by[p] for p in ps)) / len(rv)
    singles = [p for p in names if frac([p]) >= HIDE_AT]
    rules += [{'region': REGIONS[ri][0], 'when': [p], 'coverage': round(frac([p]), 3)} for p in singles]
    for a in range(len(names)):
        for b in range(a + 1, len(names)):
            pa, pb = names[a], names[b]
            if pa in singles or pb in singles: continue
            f = frac([pa, pb])
            if f >= HIDE_AT and frac([pa]) > 0.1 and frac([pb]) > 0.1:
                rules.append({'region': REGIONS[ri][0], 'when': [pa, pb], 'coverage': round(f, 3)})
for r in rules: log("rule: hide", r['region'], "when", " + ".join(r['when']), r['coverage'])

# join each piece's meshes into one object
manifest_pieces = []
for piece, objs in sorted(pieces_by.items()):
    t = objs[0]
    if len(objs) > 1:
        with bpy.context.temp_override(active_object=t, object=t, selected_objects=objs, selected_editable_objects=objs):
            bpy.ops.object.join()
    t.name = t.data.name = piece
    manifest_pieces.append({'file': 'pieces/' + piece + '.fbx', 'object': piece, 'slot': piece, 'item': piece,
                            'materials': [s.material.name for s in t.material_slots if s.material],
                            'hides': [r['region'] for r in rules if r['when'] == [piece]]})

def save_textures(objs):
    out = {}
    for o in objs:
        for s in o.material_slots:
            m = s.material
            if m is None or m.name in out or not m.use_nodes: continue
            b = next((n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
            def img_of(sock):
                if b is None or not sock.is_linked: return None
                n = sock.links[0].from_node
                for _ in range(4):
                    if n.type == 'TEX_IMAGE': return n.image
                    ins = [i for i in n.inputs if i.is_linked]
                    if not ins: return None
                    n = ins[-1].links[0].from_node if n.type == 'NORMAL_MAP' else ins[0].links[0].from_node
                return None
            e = {'blend': m.blend_method}
            for key, sock in (('base', 'Base Color'), ('normal', 'Normal'), ('emission', 'Emission Color'), ('metal', 'Metallic')):
                im = img_of(b.inputs[sock]) if b and sock in b.inputs else None
                if im is not None:
                    fn = re.sub(r'[^A-Za-z0-9_.-]+', '_', im.name)
                    fn = fn if fn.lower().endswith('.png') else fn + '.png'
                    im.filepath_raw = os.path.join(out_dir, 'Textures', fn); im.file_format = 'PNG'; im.save()
                    e[key] = fn
            e['alpha_linked'] = bool(b and b.inputs['Alpha'].is_linked)
            out[m.name] = e
    return out
materials = save_textures([body] + [bpy.data.objects[p['object']] for p in manifest_pieces])

def export(path, objs):
    for ob in bpy.data.objects: ob.select_set(ob is gw_arm or ob in objs)
    bpy.context.view_layer.objects.active = gw_arm
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={'ARMATURE', 'MESH'}, add_leaf_bones=False,
                             bake_anim=False, path_mode='STRIP', mesh_smooth_type='FACE', apply_scale_options='FBX_SCALE_ALL',
                             primary_bone_axis='Y', secondary_bone_axis='X')
for o in list(her_objs):
    if o.name in bpy.data.objects: bpy.data.objects.remove(o)
stem = re.sub(r'[^A-Za-z0-9_.-]+', '_', os.path.splitext(os.path.basename(model_glb))[0])
export(os.path.join(out_dir, stem + '_body.fbx'), [body])
for p in manifest_pieces: export(os.path.join(out_dir, p['file']), [bpy.data.objects[p['object']]])
json.dump(materials, open(os.path.join(out_dir, 'materials.json'), 'w'), indent=1)
json.dump({'model': os.path.basename(model_glb), 'avatar': os.path.basename(avatar_fbx), 'body': stem + '_body.fbx', 'bodyObject': 'Body',
           'discardUv': 'UVDiscard', 'discardUvIndex': uv_index, 'hideAt': HIDE_AT, 'bakedMaps': baked_maps,
           'regions': [{'name': n, 'tile': [c, r], 'verts': counts[i]} for i, (n, c, r, _) in enumerate(REGIONS)],
           'rules': rules, 'pieces': manifest_pieces}, open(os.path.join(out_dir, 'outfit.json'), 'w'), indent=1)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out_dir, stem + '_profile.blend'))
body.data.uv_layers[0].active_render = True
log("wrote", stem + "_body.fbx +", len(manifest_pieces), "pieces; baked", list(baked_maps))
