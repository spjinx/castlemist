# castlemist: GW2 armor as modular pieces fitted onto your own avatar (Blender, background).
#
#   blender -b --factory-startup --python castlemist_bodyfit.py -- --avatar <her.fbx> --parts <dir>
#           --out <dir> [--body <mesh name>] [--subdivide N] [--skirt-drop K] [--hide-key]
#           [--own-piece SLOT=Mesh[:n][,Mesh..]]... [--holo-color #RRGGBB] [--back-dyes id,id,id,id] [--tint Mat=0.75]...
#
# --parts is a `gw2dat_cli character-assemble ... --metres --weapons none` output folder (body.glb +
# one .glb per armor piece: GW2's body and armor on one skeleton). Her avatar is left as it is: her
# body (one merged object, the largest "Body*" mesh on her armature unless --body names it) is
# written again with one extra UV map, "GW2Discard", that puts every vertex in a Poiyomi UV Tile
# Discard tile by body region; each armor piece is fitted onto her and written on its own,
# weighted to her rig, with the regions it fully covers. The avatar then wears any mix of pieces
# by toggling them and their regions' tiles (tools/unity/CastlemistAvatar GW2Outfits).
#
# Output (--out):
#   <avatar>_body.fbx          her armature + body, with the GW2Discard UV map (scales applied, as
#                              an FBX exported from Blender with "Apply Scalings: All")
#   pieces/<NN_Slot_Name>.fbx  one per armor piece: her armature + the fitted piece
#   Textures/, materials.json  the pieces' textures and materials (glTF import's), by material
#   outfit.json                {"regions": [{tile, name, verts}], "rules": [{region, when: [pieces],
#                              coverage}], "pieces": [{file, slot, item, hides, coverage}]}: a region's
#                              tile is on (its skin discarded) while every piece of one of its rules is worn
#
# Regions (tile = (column, row) from the bottom-left of UV space, castlemist's VRChat layout kept
# where it overlaps: head (0,0), chest (1,0), hands (3,0), feet (0,1)). A vertex's region is the
# one whose bones weigh most on it; head is never hidden.
#
# The fit (each piece, in GW2's rest pose on GW2's skeleton):
#   pose       GW2's skeleton scaled to her height, every mapped joint moved onto hers, aimed along
#              her bone and stretched to its length (what hangs from it comes down in her
#              proportions); GW2's Breasts bone grown until the GW2 bust meets hers
#   drape      the surface the armor fits to: her body with the dips around her bust filled
#              (outward-only radius averaging inside a mask grown from her Boob bones) and hung
#              straight down from the tips, so cloth spans and drapes instead of following her skin
#   skin       faces drawn from the body's quadrant of GW2's character atlas (a vest's midriff) dropped
#   subdivide  every edge split --subdivide times (default 1), long edges near her body once more
#   helm       rigid: moved with her head and scaled by her skull against GW2's, never bent
#   cape       rigid: hung from the posed skeleton, spread horizontally by her torso against GW2's
#   field      GW2's posed body moved onto the drape surface along its normals; each armor vertex
#              moves with the GW2 body under it: outward in full (layers keep their distance),
#              inward only near the body; skirts stand off her thighs and hang --skirt-drop longer
#   smooth     the movement smoothed over each piece (joined, and over distance, so straps and
#              buttons ride with their cloth); no point closer to her than the gap
#   clear      her skin that still comes through a piece lifts it with a radial falloff
#   layers     boots and coat over leggings, scarf over coat
#   own        --own-piece: her own meshes for a slot (her old gauntlets), in the GW2 piece's materials
#   normals    recomputed (GW2's custom normals no longer match the moved surface)
#   weights    GW2's own, on her bones (twists and Spine02 on their mapped parent, Breasts on her bust);
#              bones only armour skins (cloth flaps, cape chains) added to her armature as GW2_<name>
#              for PhysBones; her body's weights only where GW2 leaves a vertex unweighted
# --hide-key adds the older "GW2 Armor Hide" shape key to her body instead of relying on discard.
import bpy, bmesh, sys, os, math, json, re, mathutils
import mathutils.kdtree
from mathutils import Vector, Matrix
from mathutils.bvhtree import BVHTree

def arg(name, default=None):
    a = sys.argv[sys.argv.index('--') + 1:]
    return a[a.index(name) + 1] if name in a else default
her_fbx, parts_dir, out_dir = arg('--avatar'), arg('--parts'), arg('--out')
her_body_name, hide_key = arg('--body', ''), '--hide-key' in sys.argv
subdiv = int(arg('--subdivide', '1'))
skirt_drop = float(arg('--skirt-drop', '1.3'))
# the holograph's dye (GW2 binds it at run time, not in the dat): matched to Musa's in-game gold
holo_color = arg('--holo-color', '#FFC754')
# the material of each dye channel a shader-dyed piece (a cape: dyemask + hsmnt* rows) is left on: GW2
# draws an undyed channel in Dye Remover, whose look depends on it (metal on a cape's chains, cloth on
# its glow, as the Undying Shackles Cape shows in game)
undyed = arg('--undyed', 'metal,metal,cloth,cloth').split(',')
# the back item's dyes (the account's /v2/characters/<name>/equipmenttabs; character-assemble leaves the
# back undyed): GW2 colour ids per channel, 0 = undyed; each drawn in the material --undyed names
back_dyes = [int(x) for x in arg('--back-dyes', '').split(',') if x.strip()]
# --tint Mat_3023822=0.75: a material's base darkened in Unity (a grey _Color), for one that reads lighter
# under VRChat's lighting than in game (Musa's cape chains: Midnight Fire looked rust brown, not near black)
tints = {k: float(v) for k, _, v in (t.partition('=') for t in (sys.argv[i + 1] for i, x in enumerate(sys.argv) if x == '--tint'))}
_av = sys.argv[sys.argv.index('--') + 1:]
own_specs = [_av[i + 1] for i, x in enumerate(_av) if x == '--own-piece' and i + 1 < len(_av)]
if not (her_fbx and parts_dir and out_dir):
    raise SystemExit("usage: --avatar <fbx> --parts <dir> --out <dir> [--body <mesh>] [--subdivide N] [--skirt-drop K] [--own-piece SLOT=Mesh[:n][,Mesh..]] [--holo-color #RRGGBB] [--hide-key]")
os.makedirs(os.path.join(out_dir, 'pieces'), exist_ok=True)
os.makedirs(os.path.join(out_dir, 'Textures'), exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene

def log(*a):
    print("BODYFIT", *a, flush=True)

# --- her avatar -----------------------------------------------------------
bpy.ops.import_scene.fbx(filepath=her_fbx)
her_objs = set(bpy.data.objects)
her_arm = next(o for o in her_objs if o.type == 'ARMATURE')
if her_body_name:
    her_body = bpy.data.objects[her_body_name]
else:
    her_body = max((o for o in her_objs if o.type == 'MESH' and o.name.startswith('Body')), key=lambda o: len(o.data.vertices))
log("avatar", her_arm.name, "body", her_body.name, len(her_body.data.vertices), "verts")
for o in her_objs:
    o['cm_her'] = True

# --- GW2 body + armor (one skeleton, separate files) ------------------------
pieces, gw_body_objs, gw_arm = [], [], None
# every GW2 bone of every file (a cape's chains are only in its own file's skeleton): name ->
# (parent, head, tail) in armature space, the space every file's skeleton shares
gw_bones = {}
# Bones under a scaled GW2 scene node (an unprefixed node, not a bone: or actionpoint:, with a scale of its
# own) are re-seated, with their weighted vertices, at their node-pose offset from the node's parent, at
# their bind size. The bind pose drops that scale. The Undying Shackles Cape's manacle hangs off chain C's
# end through "transform" (scale 1.49, which undoes the chain's 0.67), so GW2's bind put its hinged half
# 40 cm up the chain, where it floated; re-seated, it closes under the manacle's arch on the chain's end
# and swings open and shut with the chain's physbones
def reseat_bones(arm, meshes):
    bones = sorted(arm.data.bones, key=lambda b: len(b.parent_recursive))
    rest = {b.name: b.matrix_local.copy() for b in bones}
    pose = {b.name: arm.pose.bones[b.name].matrix.copy() for b in bones}
    def rescaled(b):
        if b.parent is None or ':' in b.name:
            return False
        return abs((pose[b.parent.name].inverted() @ pose[b.name]).to_scale()[0] - 1) > 0.02
    new = {}
    for b in bones:
        top, x = None, b
        while x.parent is not None:
            if rescaled(x):
                top = x
            x = x.parent
        if top is None:
            continue
        a = top.parent.name
        loc, rot, _ = (pose[a].inverted() @ pose[b.name]).decompose()
        new[b.name] = rest[a] @ mathutils.Matrix.LocRotScale(loc, rot, None)
    if not new:
        return
    delta = {n: m @ rest[n].inverted() for n, m in new.items()}
    for o in meshes:
        to_arm = arm.matrix_world.inverted() @ o.matrix_world
        back = to_arm.inverted()
        gi = {g.index: g.name for g in o.vertex_groups}
        for v in o.data.vertices:
            ws = [(delta[gi[g.group]], g.weight) for g in v.groups if gi.get(g.group) in delta]
            if not ws:
                continue
            tot = sum(g.weight for g in v.groups) or 1.0
            p = to_arm @ v.co
            q = p * (1 - sum(w for _, w in ws) / tot)
            for d, w in ws:
                q += (d @ p) * (w / tot)
            v.co = back @ q
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode='EDIT')
    for n, m in new.items():
        loc, rot, _ = m.decompose()
        arm.data.edit_bones[n].matrix = mathutils.Matrix.LocRotScale(loc, rot, None)
    bpy.ops.object.mode_set(mode='OBJECT')
    log("bones re-seated on their parents", arm.name, sorted(new))
for f in sorted(os.listdir(parts_dir)):
    if not f.endswith('.glb') or 'Weapon' in f:
        continue
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=os.path.join(parts_dir, f))
    new = [o for o in bpy.data.objects if o not in before]
    arm = next((o for o in new if o.type == 'ARMATURE'), None)
    meshes = [o for o in new if o.type == 'MESH' and not o.name.startswith('Icosphere')]
    if arm is not None:
        if f != 'body.glb':
            reseat_bones(arm, meshes)
        for b in arm.data.bones:
            gw_bones.setdefault(b.name, (b.parent.name if b.parent else None, b.head_local.copy(), b.tail_local.copy()))
    if f == 'body.glb':
        gw_arm = arm
        gw_body_objs = meshes
    else:
        for m in meshes:
            m['cm_piece'] = f[:-4]
        pieces += meshes
    for o in new:
        o['cm_file'] = f
log("gw body meshes", [o.name for o in gw_body_objs])
log("pieces", [(o.name, o['cm_piece'], len(o.data.vertices)) for o in pieces])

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
# each mapped bone is also stretched along its length to her bone's length (thighs, shins, arms,
# spine): what hangs from it, a skirt or a coat's tails, comes down in her proportions. Mapped bones
# are set in world space one by one, so they do not inherit their parent's stretch; the bones
# between them (cloth, Breasts) do.
for n in JM:
    if n in gw_arm.data.bones:
        gw_arm.data.bones[n].inherit_scale = 'NONE'
stretches = {}
for pb in order:
    target = her_head(JM[pb.name])
    M = gw_arm.matrix_world @ pb.matrix
    R = M.to_quaternion()
    st, ax = 1.0, 1
    aim = AIM.get(pb.name)
    if aim and aim in gw_arm.pose.bones and aim in JM:
        d_gw = gw_head(aim) - (gw_arm.matrix_world @ pb.head)
        d_her = her_head(JM[aim]) - target
        if d_gw.length > 1e-6 and d_her.length > 1e-6:
            R = d_gw.rotation_difference(d_her) @ R
            # along the bone's own axis that points at the joint it is aimed at (GW2's bones do not
            # all point along Y); a stretch along any other direction would shear what it carries
            ax = max(range(3), key=lambda i: abs((R @ Vector([1.0 if j == i else 0.0 for j in range(3)])).dot(d_her.normalized())))
            cosa = abs((R @ Vector([1.0 if j == ax else 0.0 for j in range(3)])).dot(d_her.normalized()))
            if cosa > math.cos(math.radians(20)) and not any(
                    f in pb.name for f in ('Thumb', 'Index', 'Middle', 'Ring', 'Pinky', 'Pelvis', 'Neck')):
                st = min(1.4, max(0.75, d_her.length / d_gw.length))
    stretches[pb.name] = st
    st_ax = ax if st != 1.0 else 1
    sc = M.to_scale()
    M2 = Matrix.Translation(target) @ R.to_matrix().to_4x4() @ Matrix.Diagonal([sc[i] * (st if i == st_ax else 1.0) for i in range(3)] + [1.0])
    pb.matrix = inv @ M2
    bpy.context.view_layer.update()
evb("after pose")
log("bone stretch", {k[5:]: round(v, 2) for k, v in stretches.items() if abs(v - 1) > 0.02})
log("bone scales", sorted(set(tuple(round(x,2) for x in pb.matrix.to_scale()) for pb in gw_arm.pose.bones))[:8])
err = max((gw_head(n) - her_head(JM[n])).length for n in JM if n in gw_arm.pose.bones)
log("joints placed, worst joint error", round(err, 5), "(her units; height", round(her_h, 4), ")")

# --- her bust: grow GW2's Breasts bone until its bust meets hers (as GW2's own body sliders
# do), so armor weighted to it inflates smoothly instead of being stretched vertex by vertex
pbB = gw_arm.pose.bones.get('bone:Breasts')
if pbB is not None:
    _bm = bmesh.new(); _eo = her_body.evaluated_get(bpy.context.evaluated_depsgraph_get())
    _bm.from_mesh(_eo.to_mesh()); _eo.to_mesh_clear(); _bm.transform(her_body.matrix_world)
    bmesh.ops.triangulate(_bm, faces=_bm.faces[:]); _bm.faces.ensure_lookup_table(); _bm.normal_update()
    _bvh = BVHTree.FromBMesh(_bm)
    bust = []
    for o in gw_body_objs:
        gi = o.vertex_groups.get('bone:Breasts')
        if gi is None: continue
        idx = [v.index for v in o.data.vertices if any(g.group == gi.index and g.weight > 0.5 for g in v.groups)]
        if idx: bust.append((o, idx))
    base = pbB.scale.copy()
    def bust_gap():
        dgb = bpy.context.evaluated_depsgraph_get(); ds = []
        for o, idx in bust:
            eo = o.evaluated_get(dgb); me = eo.to_mesh()
            for i in idx:
                q = o.matrix_world @ me.vertices[i].co
                loc, nrm, fi, d = _bvh.find_nearest(q)
                if loc is not None: ds.append((q - loc).dot(_bm.faces[fi].normal))
            eo.to_mesh_clear()
        ds.sort(); return ds[len(ds) // 2] if ds else 0.0
    best = (1e9, 1.0)
    for k in range(0, 31):
        f = 1.0 + 0.06 * k
        pbB.scale = base * f; bpy.context.view_layer.update()
        gap = bust_gap()
        if abs(gap + her_h * 0.002) < best[0]: best = (abs(gap + her_h * 0.002), f)
    pbB.scale = base * best[1]; bpy.context.view_layer.update()
    log("breasts bone x", round(best[1], 2), "bust verts", sum(len(i) for _, i in bust), "median gap now", round(bust_gap() / her_h, 5), "h")
    _bm.free()

# --- heads: a helm is rigid, so it is fitted as one piece (scaled and moved from GW2's posed head
# onto hers) rather than through the body field, which bends it with every feature of the face
_nz = her_head('Neck').z + (her_head('Head').z - her_head('Neck').z) * 0.5

# --- bake posed GW2 meshes to world-space static meshes ----------------------
dg = bpy.context.evaluated_depsgraph_get()
def baked(o, keep_name):
    eo = o.evaluated_get(dg)
    me = bpy.data.meshes.new_from_object(eo, preserve_all_data_layers=True, depsgraph=dg)
    me.transform(o.matrix_world)
    if me.shape_keys:
        pass
    nob = bpy.data.objects.new(keep_name, me)
    scene.collection.objects.link(nob)
    return nob
gw_body_baked = [baked(o, 'GW2Body_' + o.name) for o in gw_body_objs
                 if 'hair' not in o.name.lower() and 'under' not in o.name.lower()]
# for her rig: the bones GW2's body skins (the rest only armour skins: cloth flaps, cape chains),
# where the skeleton stands, and each armour vertex where it was before the fit (cm_rest)
body_used = {o.vertex_groups[g.group].name for o in gw_body_objs for v in o.data.vertices for g in v.groups if g.weight > 0}
gw_world = gw_arm.matrix_world.copy()
for o in pieces:
    a = o.data.attributes.get('cm_rest') or o.data.attributes.new('cm_rest', 'FLOAT_VECTOR', 'POINT')
    a.data.foreach_set('vector', [c for v in o.data.vertices for c in (o.matrix_world @ v.co)])
fitted = []
for o in pieces:
    nob = baked(o, o['cm_piece'] + '|' + o.name)
    nob['cm_piece'] = o['cm_piece']
    fitted.append(nob)
for o in gw_body_objs + pieces + [gw_arm]:
    bpy.data.objects.remove(o)
# one mesh per piece from here (its materials kept as slots): every step below then treats a piece
# as one thing, so a strap or a trim on its own material moves with the cloth it sits on
_by = {}
for o in fitted: _by.setdefault(o['cm_piece'], []).append(o)
fitted = []
for piece, objs in sorted(_by.items()):
    if len(objs) > 1:
        with bpy.context.temp_override(active_object=objs[0], object=objs[0], selected_objects=objs, selected_editable_objects=objs):
            bpy.ops.object.join()
    objs[0].name = piece + '|' + piece.split('_')[1]
    fitted.append(objs[0])
log("baked", len(gw_body_baked), "body parts,", len(fitted), "armor pieces")

# --- GW2's glow cards (a material with a view-angle ramp and diffade: the Undying Shackles Cape's 3023820)
# whose outline runs through opaque texture: their art has hard edges (the flat bar, the clipped hexagon and pill
# of 3023823), and those cards drew as white bars and shards beside the chains, which the game never shows. A
# card goes whole when any outer edge of it crosses alpha above 0.25 in its base texture
def _card_tex(m):
    if not m or not m.use_nodes: return None
    b = next((n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
    img = b and (lambda sk: (lambda n: n.image if n and n.type == 'TEX_IMAGE' else None)(sk.links[0].from_node) if sk.is_linked else None)(b.inputs['Base Color'])
    if img is None or img.size[0] == 0: return None
    return img.size[0], img.size[1], img.pixels[:]
for o in fitted:
    me = o.data
    # the back item only: the holographic helm and gloves glow from soft-edged cards of the same kind
    # whose outlines run through their art by design
    if not me.uv_layers or 'Backpack' not in o.name: continue
    cards = {}
    for i, m in enumerate(me.materials):
        roles = {m.get('gw2_extraTex%d_role' % k) for k in range(12)} if m else set()
        if m and 'ramp' in roles and 'gw2_diffade' in m.keys() and 'mask' in roles:
            t = _card_tex(m)
            if t: cards[i] = t
    if not cards: continue
    bm = bmesh.new(); bm.from_mesh(me)
    uvl = bm.loops.layers.uv[0]
    glow = [f for f in bm.faces if f.material_index in cards]
    key = lambda v: tuple(round(c, 6) for c in v.co)
    # a card is the faces sharing corners by position and uv0: each chain link carries two copies of its
    # outline strip on the same positions with different uvs (one on the soft pill, one on the bottom pill,
    # clipped where the strip ends), and only the copy that clips its art goes
    lkey = lambda l: (key(l.vert), round(l[uvl].uv.x, 4), round(l[uvl].uv.y, 4))
    parent = {}
    def find(x):
        while parent.setdefault(x, x) != x: parent[x] = parent[parent[x]]; x = parent[x]
        return x
    for f in glow:
        ks = [lkey(l) for l in f.loops]
        for k in ks[1:]: parent[find(ks[0])] = find(k)
    card = lambda f: find(lkey(f.loops[0]))
    # an outer edge borders one face by position (the cards are back-to-back pairs and the copies share
    # positions, so all faces on one quad count once); each copy is judged by its own uvs there
    edge_faces = {}
    for f in glow:
        fk = frozenset(key(v) for v in f.verts)
        for l in f.loops:
            ek = frozenset((key(l.vert), key(l.link_loop_next.vert)))
            edge_faces.setdefault(ek, {}).setdefault(fk, []).append(l)
    hard = set()
    for ek, fs in edge_faces.items():
        if len(fs) != 1: continue
        for l in next(iter(fs.values())):
            c = card(l.face)
            if c in hard: continue
            W, H, px = cards[l.face.material_index]
            (u0, v0), (u1, v1) = l[uvl].uv, l.link_loop_next[uvl].uv
            for t in range(9):
                u = (u0 + (u1 - u0) * t / 8) % 1.0; v = (v0 + (v1 - v0) * t / 8) % 1.0
                if px[(min(H - 1, int(v * H)) * W + min(W - 1, int(u * W))) * 4 + 3] > 0.25:
                    hard.add(c); break
    # and when a face of it covers a hard edge inside the art (alpha jumping by 0.3 within two texels:
    # in 3023823 only the flat bar's bottom edge)
    import numpy as np
    for i, (W, H, px) in cards.items():
        al = np.asarray(px, dtype=np.float32).reshape(H, W, 4)[..., 3]
        g = np.maximum(np.abs(al[:, 2:] - al[:, :-2])[1:-1, :], np.abs(al[2:, :] - al[:-2, :])[:, 1:-1][:, :W - 2])[:H - 2, :W - 2]
        ys, xs = np.nonzero(g > 0.3)
        if not len(ys): continue
        hu, hv = (xs + 1.5) / W, (ys + 1.5) / H
        for f in glow:
            if f.material_index != i or card(f) in hard: continue
            uv = [(l[uvl].uv.x % 1.0, l[uvl].uv.y % 1.0) for l in f.loops]
            for k in range(1, len(uv) - 1):
                (ax, ay), (bx, by), (cx, cy) = uv[0], uv[k], uv[k + 1]
                d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
                if abs(d) < 1e-12: continue
                w0 = ((by - cy) * (hu - cx) + (cx - bx) * (hv - cy)) / d
                w1 = ((cy - ay) * (hu - cx) + (ax - cx) * (hv - cy)) / d
                if np.any((w0 >= 0) & (w1 >= 0) & (w0 + w1 <= 1)):
                    hard.add(card(f)); break
    gone = [f for f in glow if card(f) in hard]
    bmesh.ops.delete(bm, geom=gone, context='FACES')
    bm.to_mesh(me); bm.free()
    log("glow cards", o.name, len(hard), "hard-edged cards cut,", len(gone), "of", len(glow), "faces")

# --- GW2 draws the skin a piece shows (a vest's midriff, a collar's neck) from the body's own quadrant
# of the character atlas, bottom right (u > 0.375, v below the middle in Blender's flipped UVs). Her
# own body is under the piece, so those faces go (only on the atlas material: a holographic or glow
# material has UVs of its own)
for o in fitted:
    me = o.data
    if not me.uv_layers: continue
    atlas = {i for i, m in enumerate(me.materials) if m and m.name.startswith('CharacterAtlas')}
    bm = bmesh.new(); bm.from_mesh(me)
    ul = bm.loops.layers.uv.active
    skin = [f for f in bm.faces if f.material_index in atlas and all(l[ul].uv.x > 0.375 and l[ul].uv.y < 0.5 for l in f.loops)]
    if skin:
        bmesh.ops.delete(bm, geom=skin, context='FACES')
        bm.to_mesh(me)
    bm.free()
    log("skin faces dropped", o.name, len(skin))

# --- surfaces --------------------------------------------------------------
def world_bm(o):
    bm = bmesh.new()
    eo = o.evaluated_get(bpy.context.evaluated_depsgraph_get())
    bm.from_mesh(eo.to_mesh())
    eo.to_mesh_clear()
    bm.transform(o.matrix_world)
    bmesh.ops.triangulate(bm, faces=bm.faces[:])
    bm.verts.ensure_lookup_table(); bm.faces.ensure_lookup_table()
    bm.normal_update()
    return bm
her_bm_real = world_bm(her_body)

# --- the surface the armor fits to: her body with the dips around her bust filled (between the
# breasts and under them), as cloth spans from tip to tip and drapes instead of following the skin
# into the cleavage. Outward-only smoothing inside a mask grown from the Boob bones' weights: a
# vertex moves only when its neighbours' average lies outside it, so the tips stay where they are.
# The body-hide key below still uses her real body. -----------------------------------------
her_bm = her_bm_real.copy()
her_bm.verts.ensure_lookup_table(); her_bm.faces.ensure_lookup_table()
bust_groups = [g.index for g in her_body.vertex_groups if g.name in ('Boob.l', 'Boob.r')]
mask = [0.0] * len(her_bm.verts)
for v in her_body.data.vertices:
    w = sum(g.weight for g in v.groups if g.group in bust_groups)
    if v.index < len(mask): mask[v.index] = min(1.0, w * 3.0)
nbs = [[e.other_vert(v).index for e in v.link_edges] for v in her_bm.verts]
for k in range(14):   # out to the cleavage, the underbust crease down to the belt, and the sides
    mask = [max([mask[i]] + [mask[j] * 0.85 for j in nbs[i]]) for i in range(len(mask))]
# one pass of a radius average (R about 4 cm) spans a cleavage at once, where neighbour smoothing
# on the subdivided body crawls; three passes, outward only, x the mask
R = her_h * 0.04
for it in range(5):
    her_bm.normal_update()
    cos = [v.co.copy() for v in her_bm.verts]
    kd = mathutils.kdtree.KDTree(len(cos))
    for i, c in enumerate(cos): kd.insert(c, i)
    kd.balance()
    for v in her_bm.verts:
        w = mask[v.index]
        if w <= 0.01:
            continue
        acc, tw = Vector(), 0.0
        for co, j, d in kd.find_range(cos[v.index], R):
            k = 1.0 - d / R
            acc += co * k; tw += k
        out = (acc / tw - cos[v.index]).dot(v.normal)
        if out > 0:
            v.co = cos[v.index] + v.normal * out * w
her_bm.normal_update()
# under the bust: cloth hangs from the tips, so below them the drape surface drops almost straight
# down (forward depth falls off by TENT per unit of height) instead of following the underbust
# crease back in. Forward is the mean normal of her bust, flattened.
fwd = sum((her_bm.verts[i].normal * mask[i] for i in range(len(mask)) if mask[i] > 0.5), Vector())
fwd.z = 0
if fwd.length > 1e-6:
    fwd.normalize()
    side = Vector((0, 0, 1)).cross(fwd)
    TENT, L, W = 0.3, her_h * 0.14, her_h * 0.02
    front = [i for i in range(len(mask)) if mask[i] > 0.01 and her_bm.verts[i].normal.dot(fwd) > 0.15]
    pts = [her_bm.verts[i].co.copy() for i in front]
    kd = mathutils.kdtree.KDTree(len(front))
    for k_, c in enumerate(pts): kd.insert(c, k_)
    kd.balance()
    moved_ = 0
    for k_, i in enumerate(front):
        c = pts[k_]; dep = c.dot(fwd); best = dep
        for co, j, d in kd.find_range(c, L):
            dz = co.z - c.z
            if dz <= 0 or abs((co - c).dot(side)) > W: continue
            best = max(best, co.dot(fwd) - dz * TENT)
        if best > dep:
            her_bm.verts[i].co = c + fwd * ((best - dep) * mask[i]); moved_ += 1
    her_bm.normal_update()
    log("drape: hung", moved_, "verts from the bust")
filled = max((her_bm.verts[i].co - her_bm_real.verts[i].co).length for i in range(len(mask)))
log("drape surface: bust mask", sum(1 for m in mask if m > 0.01), "verts, deepest fill", round(filled / her_h, 4), "h")
her_bvh = BVHTree.FromBMesh(her_bm)

# --- armor topology where it has to bend: GW2's long edges near her body split once, so a
# piece can follow her curves instead of cutting across them (UVs interpolate) ----------------
split_pieces = ('Coat', 'Leggings', 'Shoulders', 'Gloves', 'Boots')
for o in fitted:
    if not any(c in o['cm_piece'] for c in split_pieces):
        continue
    bm = bmesh.new(); bm.from_mesh(o.data)
    # --subdivide: every edge split N times (flat, the shape kept), so the piece has the vertices
    # to follow her curves smoothly; the relax below rounds the new ones off
    for _ in range(subdiv):
        bmesh.ops.subdivide_edges(bm, edges=bm.edges[:], cuts=1, use_grid_fill=True)
    long_ = [e for e in bm.edges if e.calc_length() > her_h * 0.012
             and her_bvh.find_nearest((e.verts[0].co + e.verts[1].co) / 2)[3] < her_h * 0.05]
    if long_:
        bmesh.ops.subdivide_edges(bm, edges=long_, cuts=1, use_grid_fill=True)
    bm.to_mesh(o.data); bm.free()
    log("split", o.name, len(long_), "long edges ->", len(o.data.vertices), "verts")

gw_bm = bmesh.new()
for o in gw_body_baked:
    gw_bm.from_mesh(o.data)
bmesh.ops.remove_doubles(gw_bm, verts=gw_bm.verts[:], dist=her_h * 0.0005)
bmesh.ops.triangulate(gw_bm, faces=gw_bm.faces[:])
gw_bm.verts.ensure_lookup_table(); gw_bm.faces.ensure_lookup_table(); gw_bm.normal_update()
gw_bvh = BVHTree.FromBMesh(gw_bm)

def bounds(vs):
    xs = [v.co for v in vs]
    return tuple(round(min(c[i] for c in xs), 3) for i in range(3)), tuple(round(max(c[i] for c in xs), 3) for i in range(3))
log("her body bounds", bounds(her_bm.verts), "gw body bounds", bounds(gw_bm.verts), "her body parent", her_body.parent.name if her_body.parent else None, "modifiers", [m.type for m in her_body.modifiers])
# displacement field on the GW2 body: towards her surface, capped, smoothed
cap = her_h * 0.06
D = []
far = her_h * 0.15   # her bust / hips can sit well outside GW2's: follow the normal that far
for v in gw_bm.verts:
    n = v.normal
    best = None
    for dirn in (n, -n):
        hit = her_bvh.ray_cast(v.co, dirn, far)
        if hit[0] is not None and hit[1].dot(n) > 0.2 and (best is None or hit[3] < best[3]):
            best = hit
    if best is not None:
        D.append(best[0] - v.co)
        continue
    loc, nrm, fi, dist = her_bvh.find_nearest(v.co)
    D.append((loc - v.co) if loc is not None and dist < cap else Vector())
raw = list(D)
for it in range(12):
    D2 = []
    for v in gw_bm.verts:
        acc = D[v.index] * 2.0; n = 2.0
        for e in v.link_edges:
            acc += D[e.other_vert(v).index]; n += 1
        d = acc / n
        # where her body is outside GW2's (bust, hips) keep the full outward push: smoothing
        # must not flatten those peaks back under her skin
        out_raw = raw[v.index].dot(v.normal)
        if out_raw > 0:
            short = out_raw - d.dot(v.normal)
            if short > 0:
                d = d + v.normal * short
        D2.append(d)
    D = D2
mags = sorted(d.length for d in D)
log("body offset (her units) median", round(mags[len(mags) // 2], 5), "p90", round(mags[len(mags) * 9 // 10], 5), "max", round(mags[-1], 5))

def bary(p, f):
    a, b, c = (v.co for v in f.verts)
    v0, v1, v2 = b - a, c - a, p - a
    d00, d01, d11, d20, d21 = v0.dot(v0), v0.dot(v1), v1.dot(v1), v2.dot(v0), v2.dot(v1)
    den = d00 * d11 - d01 * d01
    if abs(den) < 1e-20:
        return (1 / 3, 1 / 3, 1 / 3)
    vv = (d11 * d20 - d01 * d21) / den
    ww = (d00 * d21 - d01 * d20) / den
    return (1 - vv - ww, vv, ww)

near0, near1 = her_h * 0.03, her_h * 0.12   # full offset within near0 of the GW2 body, none past near1
gap = her_h * 0.0018                          # how far armor sits off her skin at least
# the thigh band (crotch down to the knees): skirts and chainmail stand off her legs, the coat outermost
crotch_z = (her_head('Left Leg').z + her_head('Right Leg').z) / 2
knee_z = (her_head('Left Knee').z + her_head('Right Knee').z) / 2
neck_z = her_head('Neck').z
hip_z = her_head('Hip').z
waist_z = her_head('Spine').z
band = her_h * 0.04
def leg_band(z):
    up = min(1.0, max(0.0, (crotch_z + band - z) / band))
    down = min(1.0, max(0.0, (z - knee_z) / band))
    return up * down
def welded(me):
    # GW2 splits vertices along UV seams and part edges: the copies of one point share a group, so
    # whatever is smoothed over the groups cannot open a seam
    gid, group = [], {}
    for v in me.vertices:
        gid.append(group.setdefault((round(v.co.x, 5), round(v.co.y, 5), round(v.co.z, 5)), len(group)))
    gnb = [set() for _ in range(len(group))]
    for e in me.edges:
        a_, b_ = gid[e.vertices[0]], gid[e.vertices[1]]
        if a_ != b_: gnb[a_].add(b_); gnb[b_].add(a_)
    return gid, gnb

# a helm's scale: her skull against GW2's, the median distance of each head's surface from her head
# joint (heads only: above mid-neck, within 12 % of her height; the median ignores her ears)
def head_radius(pts):
    hc = her_head('Head')
    r = sorted((p - hc).length for p in pts if p.z > _nz and (p - hc).length < her_h * 0.12)
    return r[len(r) // 2] if r else 0.0
_rg = head_radius([v.co for v in gw_bm.verts]); _rh = head_radius([v.co for v in her_bm_real.verts])
helm_scale = min(1.5, max(0.9, _rh / _rg)) if _rg > 0 else 1.0
log("head radius gw", round(_rg / her_h, 4), "hers", round(_rh / her_h, 4), "helm scale", round(helm_scale, 3))
# a cape's spread: her torso against GW2's, the median horizontal distance from her chest joint of
# each body's surface within 3 % of her height of the joint's height
def torso_radius(pts):
    cc = her_head('Chest')
    r = sorted(Vector((p.x - cc.x, p.y - cc.y)).length for p in pts if abs(p.z - cc.z) < her_h * 0.03)
    return r[len(r) // 2] if r else 0.0
_tg = torso_radius([v.co for v in gw_bm.verts]); _th = torso_radius([v.co for v in her_bm_real.verts])
cape_scale = min(1.4, max(0.9, _th / _tg)) if _tg > 0 else 1.0
log("torso radius gw", round(_tg / her_h, 4), "hers", round(_th / her_h, 4), "cape spread", round(cape_scale, 3))

def spread_of(piece):
    # how far a push or a movement spreads over a piece: cloth bends locally; a chain cape's links
    # and its effect cards move in larger pieces, so it stays chains instead of shattering
    return her_h * (0.035 if 'Backpack' in piece else 0.012)

def spatial_smooth(start, disp, r, iters=3):
    kd = mathutils.kdtree.KDTree(len(start))
    for i, c in enumerate(start): kd.insert(c, i)
    kd.balance()
    near = [[(j, 1.0 - d / r) for co, j, d in kd.find_range(c, r)] for c in start]
    for it in range(iters):
        disp = [sum((disp[j] * w for j, w in nb), Vector()) / sum(w for _, w in nb) if nb else disp[i]
                for i, nb in enumerate(near)]
    return disp

def spread_push(P, need, r):
    # each needed push spreads to everything within r (full within r/2), the largest push kept
    if not need: return
    kd = mathutils.kdtree.KDTree(len(P))
    for i, p in enumerate(P): kd.insert(p, i)
    kd.balance()
    push = {}
    for i, n in need.items():
        for co, j, d in kd.find_range(P[i], r):
            w = 1.0 if d < r * 0.5 else 1.0 - (d - r * 0.5) / (r * 0.5)
            if j not in push or (n * w).length > push[j].length: push[j] = n * w
    for j, l in push.items(): P[j] = P[j] + l

pushed_total = 0
start_co = {}   # each piece before the fit, for the relax
for o in fitted:
    me = o.data
    start_co[o.name] = [v.co.copy() for v in me.vertices]
    pushed = 0
    piece = o['cm_piece']
    if 'Helm' in piece:
        # rigid: moved with her head joint and scaled about it by helm_scale, as one piece
        hc = her_head('Head')
        for v in me.vertices:
            v.co = hc + (v.co - hc) * helm_scale
        log("fitted", o.name, "rigid, scale", round(helm_scale, 3))
        continue
    if 'Backpack' in piece:
        # rigid as well: a chain cape is links and effect cards that only read as chains unbent. It hangs
        # from the posed skeleton, spread out (horizontally, about her chest) by her torso against GW2's
        cc = her_head('Chest')
        for v in me.vertices:
            d = v.co - cc
            v.co = cc + Vector((d.x * cape_scale, d.y * cape_scale, d.z))
        log("fitted", o.name, "rigid, torso spread", round(cape_scale, 3))
        continue
    stand = her_h * (0.014 if 'Coat' in piece else 0.007 if 'Leggings' in piece else 0.0)
    # 1. the body field. Outward (her body bigger than GW2's) every layer moves the full amount, so
    # a skirt keeps its distance from the tights under it; inward only what lies on the body follows
    # (full within near0, none past near1), so loose cloth is not drawn in
    P = []
    for v in me.vertices:
        p = v.co.copy()
        loc, nrm, fi, dist = gw_bvh.find_nearest(p)
        if loc is not None:
            f = gw_bm.faces[fi]
            w = bary(loc, f)
            d = sum((D[vv.index] * wi for vv, wi in zip(f.verts, w)), Vector())
            out = d.dot(f.normal)
            k = 1.0 if dist <= near0 else max(0.0, 1.0 - (dist - near0) / (near1 - near0))
            if out > 0:
                d = f.normal * out + (d - f.normal * out) * k
            else:
                d = d * k
            p = p + d
            # 2. the thigh band: skirts and coat tails stand off her legs; a loose layer (away from
            # GW2's body to begin with, a skirt over tights) twice as far
            if stand:
                b = leg_band(p.z)
                if b > 0:
                    hl, hn, hfi, hd = her_bvh.find_nearest(p)
                    if hl is not None:
                        loose = 2.0 if dist > her_h * 0.01 else 1.0
                        p = p + her_bm.faces[hfi].normal * stand * b * loose
            # a skirt or coat tails (cloth hanging loose below her waist) hang --skirt-drop longer,
            # measured from her waist; the waistband on her body stays
            if stand and p.z < waist_z:
                lw = min(1.0, max(0.0, (dist - her_h * 0.005) / (her_h * 0.01)))
                p.z = waist_z - (waist_z - p.z) * (1.0 + (skirt_drop - 1.0) * lw)
        P.append(p)
    # 3. the movement smoothed over the piece, so it bends as one surface instead of vertex by vertex
    gid, gnb = welded(me)
    G = len(gnb)
    gd = [Vector() for _ in range(G)]; gn = [0] * G
    for i, v in enumerate(me.vertices):
        gd[gid[i]] += P[i] - v.co; gn[gid[i]] += 1
    gd = [gd[g_] / gn[g_] for g_ in range(G)]
    for it in range(10):
        gd = [d if not gnb[g_] else d + (sum((gd[j] for j in gnb[g_]), Vector()) / len(gnb[g_]) - d) * 0.5
              for g_, d in enumerate(gd)]
    disp = spatial_smooth(start_co[o.name], [gd[gid[i]] for i in range(len(me.vertices))], spread_of(piece))
    # 4. never inside her: at least the gap off the drape surface (more in the thigh band). A push
    # spreads (spread_of), so buttons, straps and trims ride out with the cloth under them instead
    # of being pressed into it
    P = [v.co + disp[i] for i, v in enumerate(me.vertices)]
    def gap_needs(P):
        need = {}
        for i, p in enumerate(P):
            hl, hn, hfi, hd = her_bvh.find_nearest(p)
            if hl is None or hd >= her_h * 0.05: continue
            g = gap
            if stand and leg_band(p.z) > 0:
                g = max(gap, stand * 0.6 * leg_band(p.z))
            fn = her_bm.faces[hfi].normal
            sd = (p - hl).dot(fn)
            if sd < g: need[i] = fn * (g - sd)
        return need
    need = gap_needs(P)
    pushed = len(need)
    spread_push(P, need, spread_of(piece))
    for i, n in gap_needs(P).items(): P[i] = P[i] + n
    for v, p in zip(me.vertices, P): v.co = p
    pushed_total += pushed
    log("fitted", o.name, len(me.vertices), "verts, pushed out", pushed)

# --- boots on her feet: GW2's foot and hers differ in length and in how they meet the ground, so each
# boot's foot (below her ankle, fading out 4 % of her height above it) is turned in the plane of her
# foot until its sole runs along hers, set on her sole, and stretched along her foot until its toe
# reaches the tips of her toes. Soles: the lowest points ahead of the ankle, a line fitted to them and
# lowered to the lowest.
_hn = [g.name for g in her_body.vertex_groups]
def _hdom(v):
    b = max(v.groups, key=lambda g: g.weight, default=None)
    return _hn[b.group] if b else ''
her_dom = [_hdom(v) for v in her_body.data.vertices]
def sole_line(pts, ank, h):
    bins = {}
    for p in pts:
        f = (p - ank).dot(h)
        if f <= 0: continue
        k = int(f / (her_h * 0.005))
        if k not in bins or p.z < bins[k][1]: bins[k] = (f, p.z)
    if len(bins) < 3: return None
    fs = [b[0] for b in bins.values()]; zs = [b[1] for b in bins.values()]
    mf, mz = sum(fs) / len(fs), sum(zs) / len(zs)
    var = sum((f - mf) ** 2 for f in fs)
    slope = sum((f - mf) * (z - mz) for f, z in zip(fs, zs)) / var if var > 1e-12 else 0.0
    a = mz - slope * mf
    a += min(z - (a + slope * f) for f, z in zip(fs, zs))   # down to the lowest point (her toe beans)
    return slope, a, max(fs)    # dz/df, z at the ankle of the line under the sole, the furthest point ahead
for o in fitted:
    if 'Boots' not in o['cm_piece']: continue
    me = o.data
    for side, other in (('Left', 'Right'), ('Right', 'Left')):
        ank, toe, oth = her_head(side + ' Foot'), her_head(side + ' Toe'), her_head(other + ' Foot')
        h = Vector((toe.x - ank.x, toe.y - ank.y, 0))
        if h.length < 1e-6: continue
        h.normalize()
        flat = lambda p, q: Vector((p.x - q.x, p.y - q.y)).length
        mine = [v.index for v in me.vertices if v.co.z < ank.z + her_h * 0.04 and flat(v.co, ank) < flat(v.co, oth)]
        hers = [her_bm_real.verts[i].co for i, d in enumerate(her_dom) if d in (side + ' Foot', side + ' Toe')]
        sh = sole_line(hers, ank, h)
        sb = sole_line([me.vertices[i].co for i in mine if me.vertices[i].co.z < ank.z], ank, h)
        if not sh or not sb:
            log("boot", side, "no sole to fit"); continue
        ang = math.atan(sh[0]) - math.atan(sb[0])
        R = Matrix.Rotation(-ang, 3, Vector((0, 0, 1)).cross(h))
        rot = {i: ank + R @ (me.vertices[i].co - ank) for i in mine}
        tip = max((p - ank).dot(h) for p in rot.values())
        k = min(1.6, max(0.8, (sh[2] + her_h * 0.004) / tip)) if tip > 1e-6 else 1.0
        for i, p in rot.items():
            f = (p - ank).dot(h)
            if f > 0: rot[i] = p + h * f * (k - 1.0)
        sb2 = sole_line([p for i, p in rot.items() if me.vertices[i].co.z < ank.z], ank, h)
        dz = (sh[1] - her_h * 0.004) - sb2[1] if sb2 else 0.0
        for i, p in rot.items():
            v = me.vertices[i]
            w = min(1.0, max(0.0, (ank.z + her_h * 0.04 - v.co.z) / (her_h * 0.04)))
            v.co = v.co.lerp(p + Vector((0, 0, dz)), w)
        log("boot", side, "turned", round(math.degrees(ang), 1), "deg, stretched", round(k, 3), "set down", round(dz / her_h, 4), "h")

# --- over her, not through her ---------------------------------------------------------
# Measured from her body: each of her vertices that pokes out through the armor nearest it
# (or comes within the gap g) lifts the armor around it along her normal, with a smooth
# radial falloff, so a piece rises over her as one surface rather than vertex by vertex.
her_n = [v.normal.copy() for v in her_bm.verts]
cover = ('Coat', 'Leggings', 'Shoulders')
R = her_h * 0.035
def through(me, g):
    abm = bmesh.new(); abm.from_mesh(me); bmesh.ops.triangulate(abm, faces=abm.faces[:])
    abvh = BVHTree.FromBMesh(abm); abm.free()
    out = []
    for v in her_bm.verts:
        q, an, fi, d = abvh.find_nearest(v.co, her_h * 0.05)
        if q is None or an.dot(her_n[v.index]) < 0.3:
            continue
        sd = (v.co - q).dot(an)          # > 0: her skin is outside the armor here
        if sd > -g:
            out.append((v.co.copy(), her_n[v.index], sd + g))
    return out
for o in fitted:
    piece = o['cm_piece']
    if not any(c in piece for c in cover):
        continue
    g = her_h * (0.007 if 'Coat' in piece or 'Shoulders' in piece else 0.004)
    me = o.data
    for it in range(2):
        pokes = through(me, g)
        if not pokes:
            break
        kd = mathutils.kdtree.KDTree(len(me.vertices))
        for v in me.vertices: kd.insert(v.co, v.index)
        kd.balance()
        lift = {}
        for c, n, need in pokes:
            for co, i, d in kd.find_range(c, R):
                w = (1.0 - d / R) ** 2
                l = n * (need * w)
                if i not in lift or l.length > lift[i].length:
                    lift[i] = l
        for i, l in lift.items():
            me.vertices[i].co += l
        log("clear", o.name, "pass", it, "her verts through it", len(pokes), "armor verts lifted", len(lift))
    log("clear", o.name, "left through", len(through(me, g * 0.5)))

# --- relax what the fit moved: the field, the edge splits and the lift leave folds and spikes where
# the low-poly GW2 panels bend most (under the bust, where a coat meets its belt). A Laplacian relax
# weighted by how far each vertex moved irons them out and leaves the untouched detail as it was. GW2
# splits vertices along UV seams: the copies are welded for it, so no seam can open. Shape keys move
# with it (the Smooth modifier cannot apply over them). One more clearance pass after.
def relax(o, start):
    # the movement (not the positions) is smoothed: a Laplacian on positions shrinks small parts,
    # straps, buttons, trims, into slivers; on the movement it irons out folds and keeps every shape
    me = o.data
    gid, gnb = welded(me)
    G = len(gnb)
    gd = [Vector() for _ in range(G)]; gn = [0] * G
    for i, v in enumerate(me.vertices):
        gd[gid[i]] += v.co - start[i]; gn[gid[i]] += 1
    gd = [gd[g_] / gn[g_] for g_ in range(G)]
    orig = [d.copy() for d in gd]
    for it in range(12):
        gd = [d if not gnb[g_] else d + (sum((gd[j] for j in gnb[g_]), Vector()) / len(gnb[g_]) - d) * 0.6
              for g_, d in enumerate(gd)]
    # then over distance, from the piece as GW2 made it: parts that are not joined to the cloth (a
    # strap, a button, a pocket flap) move as the cloth around them does
    disp = spatial_smooth(start, [gd[gid[i]] for i in range(len(me.vertices))], spread_of(o['cm_piece']))
    keys = me.shape_keys.key_blocks if me.shape_keys else None
    for i, v in enumerate(me.vertices):
        d = disp[i] - orig[gid[i]]
        v.co += d
        if keys:
            for kb in keys: kb.data[i].co += d
for o in fitted:
    piece = o['cm_piece']
    if not any(c in piece for c in cover):
        continue
    relax(o, start_co[o.name])
    g = her_h * (0.007 if 'Coat' in piece or 'Shoulders' in piece else 0.004)
    me = o.data
    pokes = through(me, g)
    if pokes:
        kd = mathutils.kdtree.KDTree(len(me.vertices))
        for v in me.vertices: kd.insert(v.co, v.index)
        kd.balance()
        lift = {}
        for c, n, need in pokes:
            for co, i, d in kd.find_range(c, R):
                l = n * (need * (1.0 - d / R) ** 2)
                if i not in lift or l.length > lift[i].length: lift[i] = l
        for i, l in lift.items(): me.vertices[i].co += l
    log("relaxed", o.name, "then lifted", len(pokes) and len(lift))

# --- layers: each piece over the ones worn under it (boots over the leggings' shins, the coat over
# their waistband, the scarf over the coat). Where an outer piece comes within LAYER_GAP of an inner
# one, or behind it, it is pushed out along her body's normal; the push spreads like the gap push
# so trims ride with their cloth. --------------------------------------------------------------
LAYERS = ['Leggings', 'Boots', 'Coat', 'Shoulders']
LAYER_GAP = her_h * 0.003
def layer_of(o):
    return next((i for i, k in enumerate(LAYERS) if k in o['cm_piece']), None)
for o in sorted((o for o in fitted if layer_of(o) is not None), key=layer_of):
    inner = [i for i in fitted if layer_of(i) is not None and layer_of(i) < layer_of(o)]
    if not inner: continue
    ib = bmesh.new()
    for i in inner: ib.from_mesh(i.data)
    bmesh.ops.triangulate(ib, faces=ib.faces[:]); ib.faces.ensure_lookup_table(); ib.normal_update()
    ibvh = BVHTree.FromBMesh(ib)
    me = o.data
    P = [v.co.copy() for v in me.vertices]
    def layer_needs():
        need = {}
        for i_, p in enumerate(P):
            q, qn, fi, d = ibvh.find_nearest(p, her_h * 0.02)
            if q is None: continue
            hl, hn, hfi, hd = her_bvh.find_nearest(p)
            if hl is None: continue
            bn = her_bm.faces[hfi].normal
            if abs(qn.dot(bn)) < 0.5: continue        # an edge-on trim of the inner piece: not a layer
            sd = (p - q).dot(bn)
            if sd < LAYER_GAP: need[i_] = bn * (LAYER_GAP - sd)
        return need
    need = layer_needs()
    spread_push(P, need, spread_of(o['cm_piece']))
    for v, p in zip(me.vertices, P): v.co = p
    ib.free()
    log("layer", o.name, "over", len(inner), "inner meshes, pushed", len(need))

# --- shading: GW2's custom normals no longer match the moved surface; recompute them --
for o in fitted:
    me = o.data
    if me.has_custom_normals:
        with bpy.context.temp_override(object=o, active_object=o, selected_objects=[o]):
            bpy.ops.mesh.customdata_custom_splitnormals_clear()
    me.shade_smooth()
    me.set_sharp_from_angle(angle=math.radians(75))   # the split edges shade smooth, not as creases
log("normals recomputed on", len(fitted), "meshes")

# --- GW2's weights, on her rig -------------------------------------------------
# Each piece keeps GW2's own skinning. A GW2 bone with one of hers (the joint map) weighs on hers;
# one only GW2's body skins besides (Spine02, the twists, COG) on its nearest mapped ancestor's;
# Breasts on her bust bones, split by side. Bones only armour skins (a skirt's cloth flaps, a cape's
# chains) come into her armature as bones of their own, GW2_<name>, hanging from the mapped ancestor
# (or her nearest mapped bone, for a chain with none), each moved as the vertices it carries were by
# the fit; Unity puts PhysBones on them. Her body's weights only for what GW2 leaves unweighted.
PORT = 'GW2_'
def port_name(n):
    return PORT + (n[5:] if n.startswith('bone:') else n)
gw_w, used = {}, set()
for o in fitted:
    names = [g.name for g in o.vertex_groups]
    gw_w[o.name] = [[(names[g.group], g.weight) for g in v.groups if g.weight > 1e-4] for v in o.data.vertices]
    used |= {n for vw in gw_w[o.name] for n, _ in vw}
def gw_rest_head(n):
    return gw_world @ gw_bones[n][1]
_mapped = sorted(set(JM.values()))
def mapped_up(n, near=None):
    start = near or n
    while n:
        if n in JM: return JM[n]
        if n == 'bone:COG': return 'Hip'
        n = gw_bones.get(n, (None,))[0]
    if start in gw_bones:   # a chain under no mapped joint: her nearest
        h = gw_rest_head(start)
        return min(_mapped, key=lambda b: (her_head(b) - h).length)
    return None
port = set()
for n in used:
    while (n in gw_bones and n not in JM and n not in body_used and n != 'bone:COG'
           and gw_bones[n][0] is not None):
        port.add(n); n = gw_bones[n][0]
_hip = her_head('Hip')
bust = {}
for b in her_arm.data.bones:
    if any(k in b.name.lower() for k in ('boob', 'breast')):
        bust[1 if her_head(b.name).x > _hip.x else -1] = b.name
def targets(n, p):
    if n in port: return [(port_name(n), 1.0)]
    if n == 'bone:Breasts' and len(bust) == 2:
        t = min(1.0, max(0.0, 0.5 + (p.x - _hip.x) / (her_h * 0.04)))
        return [(bust[1], t), (bust[-1], 1.0 - t)]
    m = mapped_up(n)
    return [(m, 1.0)] if m else None

# each ported bone: moved by the mean fit of the vertices it carries (a bone carrying none: by its
# children's, else its parent's)
acc = {n: [Vector(), 0.0] for n in port}
for o in fitted:
    ra = o.data.attributes.get('cm_rest')
    if ra is None: continue
    rest = [d.vector.copy() for d in ra.data]
    for v, vw, r in zip(o.data.vertices, gw_w[o.name], rest):
        for n, w in vw:
            if n in acc:
                acc[n][0] += (v.co - r) * w; acc[n][1] += w
kids = {}
for n in port: kids.setdefault(gw_bones[n][0], []).append(n)
_moved = {}
def moved_by(n):
    if n in _moved: return _moved[n]
    s, w = acc[n]
    if w > 0: d = s / w
    else:
        ds = [moved_by(c) for c in kids.get(n, [])]
        ds = [x for x in ds if x is not None]
        d = sum(ds, Vector()) / len(ds) if ds else None
    _moved[n] = d
    return d
def moved(n):
    while n in port:
        d = moved_by(n)
        if d is not None: return d
        n = gw_bones[n][0]
    return Vector()
def gw_depth(n):
    d = 0
    while gw_bones[n][0] is not None:
        n = gw_bones[n][0]; d += 1
    return d
if port:
    bpy.context.view_layer.objects.active = her_arm
    for ob in bpy.context.selected_objects: ob.select_set(False)
    her_arm.select_set(True)
    bpy.ops.object.mode_set(mode='EDIT')
    inv = her_arm.matrix_world.inverted()
    eb = her_arm.data.edit_bones
    for n in sorted(port, key=gw_depth):
        par, h, t = gw_bones[n]
        d = moved(n)
        b = eb.new(port_name(n))
        b.head = inv @ (gw_world @ h + d)
        b.tail = inv @ (gw_world @ t + d)
        if (b.tail - b.head).length < 1e-6:
            b.tail = b.head + (inv.to_3x3() @ Vector((0, 0, her_h * 0.02)))
        b.parent = eb[port_name(par)] if par in port else eb[mapped_up(par, n)]
        b.use_deform = True
    bpy.ops.object.mode_set(mode='OBJECT')
log("ported GW2 bones", len(port), sorted(port_name(n) for n in port if gw_bones[n][0] not in port),
    "(chain roots); hang from", sorted({mapped_up(gw_bones[n][0], n) for n in port if gw_bones[n][0] not in port}))

for o in fitted:
    o.vertex_groups.clear()
    for md in list(o.modifiers):
        o.modifiers.remove(md)
    bpy.context.view_layer.objects.active = o
    for ob in bpy.context.selected_objects:
        ob.select_set(False)
    o.select_set(True)
    dt = o.modifiers.new('weights', 'DATA_TRANSFER')
    dt.object = her_body
    dt.use_vert_data = True
    dt.data_types_verts = {'VGROUP_WEIGHTS'}
    dt.vert_mapping = 'POLYINTERP_NEAREST'
    dt.layers_vgroup_select_src = 'ALL'
    dt.layers_vgroup_select_dst = 'NAME'
    bpy.ops.object.datalayout_transfer(modifier=dt.name)
    bpy.ops.object.modifier_apply(modifier=dt.name)
    # GW2's weights over hers, hers kept only for what GW2's do not place
    names = [g.name for g in o.vertex_groups]
    body_w = [[(names[g.group], g.weight) for g in v.groups if g.weight > 1e-4] for v in o.data.vertices]
    new_w, from_body = [], 0
    for v, vw, bw in zip(o.data.vertices, gw_w[o.name], body_w):
        ws, miss = {}, 0.0
        for n, w in vw:
            tg = targets(n, v.co)
            if tg is None: miss += w; continue
            for b, f in tg: ws[b] = ws.get(b, 0.0) + w * f
        if not ws: miss = 1.0
        if miss > 0:
            from_body += 1
            bt = sum(w for _, w in bw) or 1.0
            for b, w in bw: ws[b] = ws.get(b, 0.0) + miss * w / bt
        t = sum(ws.values()) or 1.0
        new_w.append({b: w / t for b, w in ws.items() if w / t > 1e-4})
    o.vertex_groups.clear()
    vgs = {}
    for i, ws in enumerate(new_w):
        for b, w in ws.items():
            if b not in vgs: vgs[b] = o.vertex_groups.new(name=b)
            vgs[b].add([i], w, 'REPLACE')
    log("weights", o.name, "GW2's on", len(vgs), "bones;", from_body, "vertices partly from her body")
    # into her armature's space, parented and deformed by it
    o.parent = her_arm
    o.matrix_parent_inverse = her_arm.matrix_world.inverted()
    am = o.modifiers.new('Armature', 'ARMATURE')
    am.object = her_arm
    log("weights", o.name, len(o.vertex_groups), "groups")

for o in gw_body_baked:
    bpy.data.objects.remove(o)

# --- pieces of her own (--own-piece SLOT=Mesh[:n][,Mesh..]): meshes of her avatar, already fitted and
# rigged (her old gauntlets), stand in for the GW2 piece of that slot. Each is cut to the slot's bones
# (the faces whose vertices all weigh most on them; :n keeps only material slot n) and wears the GW2
# piece's materials, so its dyes: a mesh named Holo* the piece's holographic material, the rest its
# atlas (GW2's character atlas has one layout, so a GW2 rip's UVs land on it)
OWN_BONES = {'Gloves': ('Arm', 'Elbow', 'Wrist', 'Hand', 'thumb', 'index', 'middle', 'ring', 'pinky'),
             'Boots': ('Knee', 'Foot', 'Toe'), 'Helm': ('Head', 'Helmet', 'Neck')}
for spec in own_specs:
    slot, srcs = spec.split('=', 1)
    gw = next((o for o in fitted if '_' + slot + '_' in o['cm_piece']), None)
    if gw is None:
        log("own piece", slot, ": no GW2 piece in that slot"); continue
    mats = [m for m in gw.data.materials if m]
    holo = next((m for m in mats if 'gw2_slscale' in m.keys()), None)
    atlas = next((m for m in mats if m.name.startswith('CharacterAtlas')), mats[0] if mats else None)
    keep = OWN_BONES.get(slot, ())
    parts = []
    for src in srcs.split(','):
        name, _, mi = src.partition(':')
        so = bpy.data.objects.get(name)
        if so is None or so.type != 'MESH':
            log("own piece", slot, ": no mesh", name); continue
        o = so.copy(); o.data = so.data.copy(); scene.collection.objects.link(o)
        gnames = [g.name for g in o.vertex_groups]
        def dom(v):
            b = max(v.groups, key=lambda g: g.weight, default=None)
            return gnames[b.group] if b else ''
        # a slot bone or one hanging under it (her gauntlets' floating crystals ride crystal1-3 under
        # each elbow)
        def in_slot(bname):
            b = her_arm.data.bones.get(bname)
            names = [bname] + ([p.name for p in b.parent_recursive] if b else [])
            return any(k in n for n in names for k in keep)
        slot_of = {n: in_slot(n) for n in gnames}
        ok = [slot_of.get(dom(v), False) if keep else True for v in o.data.vertices]
        bm = bmesh.new(); bm.from_mesh(o.data)
        cut = [f for f in bm.faces if (mi != '' and f.material_index != int(mi)) or not all(ok[v.index] for v in f.verts)]
        bmesh.ops.delete(bm, geom=cut, context='FACES')
        bm.to_mesh(o.data); bm.free()
        o.data.materials.clear()
        o.data.materials.append(holo if (holo and name.lower().startswith('holo')) else atlas)
        for f in o.data.polygons: f.material_index = 0
        log("own piece", slot, name, len(o.data.polygons), "faces kept,", o.data.materials[0].name if o.data.materials[0] else None)
        parts.append(o)
    if not parts: continue
    if len(parts) > 1:
        with bpy.context.temp_override(active_object=parts[0], object=parts[0], selected_objects=parts, selected_editable_objects=parts):
            bpy.ops.object.join()
    own = parts[0]
    own['cm_piece'] = gw['cm_piece']
    if 'cm_her' in own: del own['cm_her']
    own.name = gw['cm_piece'] + '|own'
    fitted[fitted.index(gw)] = own
    bpy.data.objects.remove(gw)



def add_hide_key():
    # --- her body under the armor: a shape key that sinks the skin the armor covers, so VRChat's
    # depth never shows skin through it. Covered: the ray along her normal, from just under her
    # skin, meets a covering piece within reach (an outer face). Depth: a fixed tuck, more where the
    # armor sits under her skin; smoothed over her surface so the edge of the tuck has no step. ----
    hide_pieces = ('Coat', 'Leggings', 'Boots', 'Gloves', 'Shoulders')
    abm = bmesh.new()
    for o in fitted:
        if any(c in o['cm_piece'] for c in hide_pieces):
            abm.from_mesh(o.data)   # world space already (the armature modifier is not applied here)
    bmesh.ops.triangulate(abm, faces=abm.faces[:])
    abvh = BVHTree.FromBMesh(abm); abm.free()
    sink, reach, tuck = her_h * 0.02, her_h * 0.05, her_h * 0.006
    depth = [0.0] * len(her_bm_real.verts)
    for v in her_bm_real.verts:
        n = v.normal
        hit = abvh.ray_cast(v.co - n * sink, n, sink + reach)
        if hit[0] is None:
            continue
        t = hit[3] - sink   # the armor's height over her skin
        depth[v.index] = tuck + max(0.0, -t)
    covered = sum(1 for d in depth if d > 0)
    nb = [[e.other_vert(v).index for e in v.link_edges] for v in her_bm_real.verts]
    for k in range(2):   # fill pin holes between covered verts, then soften the rim
        depth = [max(depth[i], sum(depth[j] for j in nb[i]) / max(len(nb[i]), 1)) if depth[i] == 0 and nb[i] and
                 sum(1 for j in nb[i] if depth[j] > 0) * 2 > len(nb[i]) else depth[i] for i in range(len(depth))]
    for k in range(2):
        depth = [(depth[i] * 2 + sum(depth[j] for j in nb[i])) / (2 + len(nb[i])) if depth[i] > 0 else depth[i] for i in range(len(depth))]
    if her_body.data.shape_keys is None:
        her_body.shape_key_add(name='Basis', from_mix=False)
    key = her_body.data.shape_keys.key_blocks.get('GW2 Armor Hide') or her_body.shape_key_add(name='GW2 Armor Hide', from_mix=False)
    inv = her_body.matrix_world.inverted().to_3x3()
    basis = her_body.data.shape_keys.reference_key
    for v in her_bm_real.verts:
        d = depth[v.index]
        key.data[v.index].co = basis.data[v.index].co + (inv @ (-v.normal * d) if d > 0 else Vector())
    key.value = 1.0
    log("body hide key: covered", covered, "of", len(her_bm_real.verts), "verts, deepest", round(max(depth) / her_h, 4), "h")

# --- regions on her body: the bones that weigh most on a vertex name its region -----------------
REGIONS = [  # (name, tile column, tile row, bone name patterns)
    ('head',      0, 0, None),   # the rest: head, face, hair, flowers, ... never hidden
    ('chest',     1, 0, ('Chest', 'Shoulder', 'Boob')),
    ('thighs',    2, 0, ('Leg',)),
    ('hands',     3, 0, ('Wrist', 'thumb.', 'index.', 'middle.', 'ring.', 'pinky.')),
    ('feet',      0, 1, ('Foot', 'Toe')),
    ('upperarms', 2, 1, ('Arm',)),
    ('forearms',  3, 1, ('Elbow',)),
    ('shins',     0, 2, ('Knee',)),
    ('belly',     1, 2, ('Spine',)),
    ('hips',      2, 2, ('Hip', 'Butt')),
    ('neck',      3, 2, ('Neck',)),
]


def region_of_group(name):
    words = name.replace('.', ' ').split()
    for ri, (rn, c, r, pats) in enumerate(REGIONS):
        if not pats:
            continue
        for p in pats:
            if p.endswith('.'):
                if name.startswith(p):
                    return ri
            elif p in words:
                return ri
    return 0


group_region = {g.index: region_of_group(g.name) for g in her_body.vertex_groups}
vert_region = []
for v in her_body.data.vertices:
    acc = {}
    for g in v.groups:
        r = group_region.get(g.group, 0)
        acc[r] = acc.get(r, 0.0) + g.weight
    vert_region.append(max(acc, key=acc.get) if acc else 0)
counts = [vert_region.count(i) for i in range(len(REGIONS))]
log("regions", {REGIONS[i][0]: counts[i] for i in range(len(REGIONS))})

# the GW2Discard UV map: every loop of a vertex at its region's tile centre
me = her_body.data
uv = me.uv_layers.get('GW2Discard') or me.uv_layers.new(name='GW2Discard')
for loop in me.loops:
    _, c, r, _ = REGIONS[vert_region[loop.vertex_index]]
    uv.data[loop.index].uv = (c + 0.5, r + 0.5)
uv_index = [l.name for l in me.uv_layers].index('GW2Discard')
log("GW2Discard is UV map", uv_index, "of", len(me.uv_layers))

# --- which regions each piece covers: her skin under the piece (a ray along her normal, from just
# under her skin, meets the piece within reach), as a fraction of each region's vertices ----------
real = her_bm_real
real.verts.ensure_lookup_table()
pieces_by = {}
for o in fitted:
    pieces_by.setdefault(o['cm_piece'], []).append(o)
coverage = {}
covered_by = {}   # piece -> the set of her vertices it covers
REACH = her_h * 0.12   # the draped coat stands well off her skin across the bust
for piece, objs in pieces_by.items():
    pbm = bmesh.new()
    for o in objs:
        pbm.from_mesh(o.data)   # world space (the armature modifier is not applied)
    bmesh.ops.triangulate(pbm, faces=pbm.faces[:])
    pbvh = BVHTree.FromBMesh(pbm)
    pbm.free()
    hit_n = [0] * len(REGIONS)
    hit = set()
    for v in real.verts:
        h = pbvh.ray_cast(v.co - v.normal * her_h * 0.02, v.normal, REACH)
        if h[0] is not None:
            hit_n[vert_region[v.index]] += 1
            hit.add(v.index)
    covered_by[piece] = hit
    coverage[piece] = {REGIONS[i][0]: round(hit_n[i] / counts[i], 3)
                       for i in range(1, len(REGIONS)) if counts[i] and hit_n[i]}
    log("covers", piece, coverage[piece])
HIDE_AT = 0.85   # a region is hidden under a piece that covers this much of it

# Rules for the avatar's toggles: a region's tile turns on (the skin there is discarded) when every
# piece of a rule is worn. One piece alone where it covers HIDE_AT of the region; else the pairs of
# pieces that cover it together (her hips: the coat's skirt and the leggings).
rules = []
# back items (capes, chains, wings) never hide skin: GW2 hides no body part for them, and they are
# open enough that skin shows through
NEVER_HIDE = ('Backpack',)
names = sorted(p for p in pieces_by if not any(('_' + n + '_') in p for n in NEVER_HIDE))
region_verts = [[i for i, r in enumerate(vert_region) if r == ri] for ri in range(len(REGIONS))]
for ri in range(1, len(REGIONS)):
    rv = region_verts[ri]
    if not rv:
        continue
    def frac(ps):
        return sum(1 for i in rv if any(i in covered_by[p] for p in ps)) / len(rv)
    singles = [p for p in names if frac([p]) >= HIDE_AT]
    for p in singles:
        rules.append({'region': REGIONS[ri][0], 'when': [p], 'coverage': round(frac([p]), 3)})
    for a in range(len(names)):
        for b in range(a + 1, len(names)):
            pa, pb = names[a], names[b]
            if pa in singles or pb in singles:
                continue
            f = frac([pa, pb])
            if f >= HIDE_AT and frac([pa]) > 0.1 and frac([pb]) > 0.1:
                rules.append({'region': REGIONS[ri][0], 'when': [pa, pb], 'coverage': round(f, 3)})
for r in rules:
    log("rule: hide", r['region'], "when", " + ".join(r['when']), "(", r['coverage'], ")")

if hide_key:
    add_hide_key()

# --- one object per piece, textures out, files out -----------------------------------------------
def safe(n):
    return re.sub(r'[^A-Za-z0-9_.-]+', '_', n)


saved_img = {}


def save_img(img):
    if img is None:
        return None
    if img.name not in saved_img:
        fn = safe(img.name)
        if not fn.lower().endswith('.png'):
            fn += '.png'
        img.filepath_raw = os.path.join(out_dir, 'Textures', fn)
        img.file_format = 'PNG'
        img.save()
        saved_img[img.name] = fn
    return saved_img[img.name]


def linked_image(sock):
    if sock is None or not sock.is_linked:
        return None
    n = sock.links[0].from_node
    for _ in range(4):
        if n.type == 'TEX_IMAGE':
            return n.image
        ins = [i for i in n.inputs if i.is_linked]
        if not ins:
            return None
        n = ins[-1].links[0].from_node if n.type == 'NORMAL_MAP' else ins[0].links[0].from_node
    return None


# GW2's holographic material (1709900; Castlemist/GW2's holo block, see GW2Core.cginc): its constants
# (the glTF extras, gw2_*) and its textures, which the glTF keeps by GW2 file id, most of them unused
# by any glTF slot (so not imported): read from the part files themselves
def glb_images(path):
    import struct
    b = open(path, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    j = json.loads(b[20:20 + n]); off = 20 + n + 8
    out = {}
    for im in j.get('images', []):
        if 'bufferView' in im:
            bv = j['bufferViews'][im['bufferView']]
            o = off + bv.get('byteOffset', 0)
            out[im.get('name', '')] = b[o:o + bv['byteLength']]
    return out
part_images = {}
for f in sorted(os.listdir(parts_dir)):
    if f.endswith('.glb'): part_images.update(glb_images(os.path.join(parts_dir, f)))
def save_part_image(file_id):
    data = part_images.get(str(file_id))
    if data is None: return None
    fn = 'gw2_%s.png' % file_id
    with open(os.path.join(out_dir, 'Textures', fn), 'wb') as fh: fh.write(data)
    return fn
# GW2's dye matrix (ripper/dye.cpp dye_matrix, on 0..255 BGR) and the shader's rows from it (0..1 RGB);
# Dye Remover per material, from the API's /v2/colors/1
DYE_REMOVER = {'cloth': (15, 1.25, 38, 0.28125, 1.44531), 'leather': (-8, 1, 34, 0.3125, 1.09375),
               'metal': (5, 1.05469, 38, 0.101562, 1.36719), 'fur': (15, 1.25, 38, 0.28125, 1.44531)}
def dye_rows(brightness, contrast, hue, saturation, lightness):
    b, h = brightness / 128.0, math.radians(hue)
    M = Matrix.Identity(4)
    if b != 0 or contrast != 1:
        t = 128 * (2 * b + 1 - contrast)
        M = Matrix(((contrast, 0, 0, t), (0, contrast, 0, t), (0, 0, contrast, t), (0, 0, 0, 1))) @ M
    if h != 0 or saturation != 1 or lightness != 1:
        M = Matrix(((0.707107, 0, -0.707107, 0), (-0.408248, 0.816497, -0.408248, 0), (0.57735, 0.57735, 0.57735, 0), (0, 0, 0, 1))) @ M
        c, sn = math.cos(h) * saturation, math.sin(h) * saturation
        M = Matrix(((c, sn, 0, 0), (-sn, c, 0, 0), (0, 0, lightness, 0), (0, 0, 0, 1))) @ M
        M = Matrix(((0.707107, -0.408248, 0.57735, 0), (0, 0.816497, 0.57735, 0), (-0.707107, -0.408248, 0.57735, 0), (0, 0, 0, 1))) @ M
    return [[M[2 - i][2 - j] for j in range(3)] + [M[2 - i][3] / 255.0] for i in range(3)]
def colour_values(ids):
    # brightness, contrast, hue, saturation, lightness per material, from the public /v2/colors
    ids = sorted({i for i in ids if i > 0})
    if not ids: return {}
    import urllib.request
    with urllib.request.urlopen('https://api.guildwars2.com/v2/colors?ids=' + ','.join(map(str, ids)), timeout=30) as r:
        js = json.load(r)
    return {c['id']: {k: (c[k]['brightness'], c[k]['contrast'], c[k]['hue'], c[k]['saturation'], c[k]['lightness'])
                      for k in ('cloth', 'leather', 'metal') if k in c} for c in js}
back_colours = colour_values(back_dyes)
back_dyes += [0] * (4 - len(back_dyes))
def dye_entry(m):
    # a material GW2 dyes in its shader: c = lerp(c, rows_i . (c, 1), dyemask_i) per channel
    if 'gw2_hsmntb' not in m.keys(): return None
    if 'gw2_dyebaked' in m.keys():   # the export put the dyes into the base colour: a second pass would dye them again
        if any(back_dyes): print('BACK_DYES ignored for', m.name, '- the export already has its dyes. Pick them in the character manifest.')
        return None
    i = next((i for i in range(12) if m.get('gw2_extraTex%d_role' % i) == 'dyemask'), None)
    if i is None: return None
    mask = save_part_image(m['gw2_extraTex%d_fileId' % i])
    if mask is None: return None
    mat = lambda ch: undyed[ch] if ch < len(undyed) and undyed[ch] in DYE_REMOVER else 'cloth'
    rows = [dye_rows(*(back_colours.get(back_dyes[ch], {}).get(mat(ch)) or DYE_REMOVER[mat(ch)])) for ch in range(4)]
    return {'mask': mask, 'uv': int(m.get('gw2_extraTex%d_uvIndex' % i, 0)), 'rows': [x for ch in rows for r in ch for x in r]}   # 4 channels x 3 rows x 4, flat for Unity's JsonUtility

def fade_entry(m):
    # GW2's glow cards (a cape's 3023820, ps 11): alpha = ramp(|N.V|) x base alpha x mask x diffade x soft depth fade, so a
    # card seen edge-on vanishes; drawn additively (its renderState: SrcAlpha, One). The glTF keeps no blend
    # factors, so a blended material with a view-angle ramp is taken as one of these (mskfade, 0 here, not ported)
    roles = {m.get('gw2_extraTex%d_role' % i): i for i in range(12) if m.get('gw2_extraTex%d_role' % i)}
    if 'ramp' not in roles or 'gw2_diffade' not in m.keys(): return None
    ramp = save_part_image(m['gw2_extraTex%d_fileId' % roles['ramp']])
    if ramp is None: return None
    mi = roles.get('mask')
    mask = save_part_image(m['gw2_extraTex%d_fileId' % mi]) if mi is not None else None
    return {'ramp': ramp, 'mask': mask, 'mask_uv': int(m.get('gw2_extraTex%d_uvIndex' % mi, 0)) if mask else 0,
            'scale': float(m['gw2_diffade']), 'additive': True,
            # its soft depth fade (depdist, GW2 inches -> metres): a card fades out where it sits close in
            # front of other geometry, so the glow shows only around the links, never over them
            'depth': float(m.get('gw2_depdist', 0)) * 0.0254}

def holo_entry(m, base_img):
    k = lambda n, d: float(m.get('gw2_' + n, d))
    roles = {m.get('gw2_extraTex%d_role' % i): m.get('gw2_extraTex%d_fileId' % i) for i in range(12) if m.get('gw2_extraTex%d_role' % i)}
    c = holo_color.lstrip('#')
    return {'cloud': save_part_image(base_img.name.split('.')[0]) if base_img else None,
            'scan': save_part_image(roles.get('scanlines')), 'detail': save_part_image(roles.get('mask')),
            'hex': save_part_image(roles.get('maskb')), 'ramp': save_part_image(roles.get('ramp')),
            'flow': save_part_image(roles.get('flow')),
            'a': [k('slscale', 60), k('slscrll', 0.3), k('cldpowr', 0.2), k('addopct', 1.9)],
            'b': [k('dtlscal', 0.5), k('dtlspd', 0.4), k('dtlopct', 2.2), k('hexopct', 2.5)],
            'c': [k('flwscal', 0.1), k('flowspd', 0.3), k('diffade', 1), k('frnlstr', 0.1)],
            'd': [k('infrpwr', 0.01), k('outfrpw', 0.01)],
            'color': [int(c[i:i + 2], 16) / 255.0 for i in (0, 2, 4)]}

materials = {}
manifest_pieces = []
region_order = [x[0] for x in REGIONS]
for piece, objs in sorted(pieces_by.items()):
    target = objs[0]
    if len(objs) > 1:
        with bpy.context.temp_override(active_object=target, object=target, selected_objects=objs, selected_editable_objects=objs):
            bpy.ops.object.join()
    target.name = piece
    target.data.name = piece
    for slot in target.material_slots:
        m = slot.material
        if m is None or m.name in materials or not m.use_nodes:
            continue
        b = next((n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)
        e = {'blend': m.blend_method, 'double_sided': not m.use_backface_culling}
        if b:
            e['base'] = save_img(linked_image(b.inputs['Base Color']))
            e['normal'] = save_img(linked_image(b.inputs['Normal']))
            e['alpha_linked'] = b.inputs['Alpha'].is_linked
            e['emission'] = save_img(linked_image(b.inputs['Emission Color'])) if 'Emission Color' in b.inputs else None
            e['metal'] = save_img(linked_image(b.inputs['Metallic']))
            if 'gw2_slscale' in m.keys():
                e['holo'] = holo_entry(m, linked_image(b.inputs['Base Color']))
            d = dye_entry(m)
            if d: e['dye'] = d
            f = None if 'holo' in e else fade_entry(m)
            if f: e['fade'] = f
        if m.name in tints: e['tint'] = tints[m.name]
        materials[m.name] = e
    mm = re.match(r'(\d+)_([^_]+)_(.*)', piece)
    slot_name, item = (mm.group(2), mm.group(3).replace('_', ' ')) if mm else (piece, piece)
    cov = coverage.get(piece, {})
    manifest_pieces.append({'file': 'pieces/' + piece + '.fbx', 'object': piece, 'slot': slot_name, 'item': item,
                            'materials': [s.material.name for s in target.material_slots if s.material],
                            'hides': sorted([r['region'] for r in rules if r['when'] == [piece]], key=region_order.index),
                            'coverage': cov})


def export(path, objs):
    for ob in bpy.data.objects:
        ob.select_set(ob is her_arm or ob in objs)
    bpy.context.view_layer.objects.active = her_arm
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={'ARMATURE', 'MESH'}, add_leaf_bones=False,
                             bake_anim=False, path_mode='STRIP', mesh_smooth_type='FACE', apply_scale_options='FBX_SCALE_ALL')


stem = safe(os.path.splitext(os.path.basename(her_fbx))[0])
export(os.path.join(out_dir, stem + '_body.fbx'), [her_body])
for p in manifest_pieces:
    export(os.path.join(out_dir, p['file']), [bpy.data.objects[p['object']]])
json.dump(materials, open(os.path.join(out_dir, 'materials.json'), 'w'), indent=1)
outfit = {'avatar': os.path.basename(her_fbx), 'body': stem + '_body.fbx', 'bodyObject': her_body.name,
          'discardUv': 'GW2Discard', 'discardUvIndex': uv_index, 'hideAt': HIDE_AT,
          'regions': [{'name': n, 'tile': [c, r], 'verts': counts[i]} for i, (n, c, r, _) in enumerate(REGIONS)],
          'rules': rules, 'pieces': manifest_pieces}
json.dump(outfit, open(os.path.join(out_dir, 'outfit.json'), 'w'), indent=1)
bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out_dir, stem + '_outfit.blend'))
log("wrote", len(manifest_pieces), "pieces,", len(saved_img), "textures; hides:",
    {p['object']: p['hides'] for p in manifest_pieces})
