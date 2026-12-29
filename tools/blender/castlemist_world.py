"""castlemist world export -> Blender / FBX (sub-project 4).

Headless:
    blender -b --factory-startup -P castlemist_world.py -- <command> [<command> ...]

Commands run in order, in one Blender session:
    --to-fbx <exportDir>          every .glb under <exportDir> (probe.glb, cells/*.glb,
                                  models/*/*.glb) to a .fbx beside it; files whose .fbx
                                  is newer than the .glb are skipped. Prints
                                  TO_FBX converted=<n> skipped=<n> failed=<n> seconds=<s>;
                                  a file that fails is reported and the rest still run.
                                  Each .fbx is written to a temporary file and renamed.
                                  Then the manifest's fbx fields are set to the .fbx
                                  files present (TO_FBX_MANIFEST fbxSet=<n>), as
                                  gw2dat_cli world-fbx does, so Unity can import
    --to-fbx-file <file.glb>      that one .glb to a .fbx beside it, always (the Unity
                                  export names each file it wrote; nothing else in the
                                  folder is touched). Prints TO_FBX_FAIL on a failure.
    --import <exportDir> [--no-colliders] [--no-dark-decal] [--no-sounds] [--lights day|night|off] [--scale 1.0] [--verify]
                         [--save <file.blend>]
                                  builds the scene (spec D6 "Blender"), see import_world();
                                  every foliage record (world-foliage D8) becomes a point of
                                  one geometry-nodes object per (cell, model)
    --check-probe <file.glb|fbx>  imports the frame probe into an empty scene and prints
                                  PROBE east=(x,y,z) north=(..) up=(..) negScale=<0|1> OK
                                  or ... FAIL <axis>
    --check-skinned-probe <file.glb|fbx>
                                  the skinned probe (tests/world_export_synthetic.h
                                  skinned_probe()): bar centres at the clip's first and
                                  last frame, winding and mirroring; prints
                                  SKINNED_PROBE ... negScale=<0|1> OK or ... FAIL <why>

Spec: docs/superpowers/specs/2026-10-15-world-export-design.md D6 ("Blender",
"Frame probe"). The expected directions are exportgltf::frame_probe_expect()
(include/castlemist/exportgltf/world_probe.h), from world/frame.h's
map_to_blender: east +X, north +Y, up +Z, bar lengths 3 : 2 : 1.

Frame of a .glb. Every world .glb has the root GW2_MapToGltf = map_to_gltf_root(1),
a reflection; imported raw, every object under it has det < 0. bake_objects()
removes it before anything is measured, instanced or exported:
  * meshes get their world transform applied into the vertex data, and the
    mirrored ones their winding flipped back (Mesh.flip_normals); the .glb's own
    normals are set again after that;
  * an armature is rebuilt at identity in the same un-mirrored frame: with W its
    world matrix (W = s Q, Q orthogonal, det W < 0) and F = diag(1, 1, -1) in bone
    space, every rest bone R becomes Q R F with its head at W head, and every pose
    / keyframe basis P becomes F P F (location z, quaternion x and y, euler x and
    y negate; locations scale by s). Then each bone's deform is W D W^-1, so the
    skinned mesh, baked to W v, deforms exactly as before -- with no det < 0 left.
    Measured by --check-skinned-probe on the .glb and on its .fbx.

FBX axis settings (Task 1 frame probe, measured 2026-10-15 with Blender 4.5 and
Unity 6000.0.42f1; the same on 2022.3.22f1, Task 12): the VRChat script's model mode, axis_forward='-Z',
axis_up='Y'. Unity honours the axis system the FBX declares, so axis_forward
'-Z' and 'Z' import to the same world result there. What decides Unity's
result is ModelImporter.bakeAxisConversion: off, east and north come out as
-X and -Z (a 180 degree turn about Y); on, they come out as +X and +Z, as
map_to_unity says. The importer sets it on (FrameProbe.BakeAxisConversion).
Armature models go through the same settings (their armature is at identity
after the bake, so bake_space_transform stays off for every file).

Textures in the FBX (ruling W8): not embedded and not copied. path_mode='RELATIVE'
writes each image's path relative to the .fbx, so a model's FBX points at the
shared pool (../../textures/<fileId>.png) and a cell's at its own PNGs, the files
already in the folder. Unity's importer builds its materials from materials.json
(spec D6) and only needs the FBX for geometry, rig and clips.
"""
import contextlib
import functools
import hashlib
import json
import math
import os
import re
import struct
import sys
import time

import bpy
import numpy as np
from io_scene_fbx import parse_fbx
from mathutils import Matrix, Quaternion, Vector
from mathutils.kdtree import KDTree

# Blender's -Y (its "forward") -> FBX -Z: castlemist_vrchat.py's setting.
FBX_AXIS_FORWARD = '-Z'
FBX_AXIS_UP = 'Y'

PROBE_EXPECT = {"east": (1.0, 0.0, 0.0), "north": (0.0, 1.0, 0.0), "up": (0.0, 0.0, 1.0)}
PROBE_BARS = {"east": "Probe_East", "north": "Probe_North", "up": "Probe_Up"}
PROBE_LENGTHS = (3.0, 2.0, 1.0)
PROBE_ROOTS = ("GW2_MapToGltf", "probe")

# map -> Blender (world/frame.h map_to_blender): (x, y, z) -> (x, y, -z).
C_B = Matrix(((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, -1, 0), (0, 0, 0, 1)))
# Unity (map_to_unity: (x, -z, y)) -> Blender: swap y and z.
P_UB = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))

# The skinned probe's bar centres (Blender frame) at the clip's first and last frame.
SKINNED_EXPECT = {
    "East": ((150.0, 0.0, 0.0), (250.0, 0.0, 0.0)),
    "North": ((0.0, 100.0, 0.0), (-100.0, 0.0, 0.0)),
    "Up": ((0.0, 0.0, 50.0), (0.0, 0.0, 100.0)),
}
SKINNED_TOLERANCE = 0.5

_SUFFIX = re.compile(r"\.\d{3,}$")

# castlemist-foliage-1 (world-foliage spec D7): 100 bytes, little-endian.
FOLIAGE_RECORD = struct.Struct("<IHHI12f3f4f3f")
FOLIAGE_GROUP = "CM_Foliage"
FOLIAGE_MODES = ("off", "colliders", "trees", "all")


def _validator():
    """tools/world/validate_manifest.py: the keep rule (fmix32 thinning, colliders always kept) and the Foliage
    mode filter are shared with the validator's plan and the Unity importer, so the counts agree."""
    import importlib.util
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "world", "validate_manifest.py")
    spec = importlib.util.spec_from_file_location("castlemist_validate_manifest", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def base_name(name):
    """A name without Blender's ".001" de-duplication suffix."""
    return _SUFFIX.sub("", name)


_LOD_SUFFIX = re.compile(r"_LOD(\d+)$")


def lod_level(name):
    """Task 15b: k for a world model's "<LOD0 node>_LOD<k>" object, else 0 (LOD0)."""
    m = _LOD_SUFFIX.search(base_name(name))
    return int(m.group(1)) if m else 0


def empty_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)


# glTF (x, y, z) -> Blender (x, -z, y): the glTF importer's axis conversion.
GLTF_TO_BLENDER = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
TMP_MARK = ".castlemist_tmp"
# Per process, so two Blenders on one export never share a temporary file (final review M8).
TMP_SUFFIX = "%s%d.glb" % (TMP_MARK, os.getpid())


def _read_glb(path):
    import struct
    with open(path, "rb") as f:
        data = f.read()
    if len(data) < 20 or data[:4] != b"glTF":
        return None
    n, kind = struct.unpack_from("<II", data, 12)
    if kind != 0x4E4F534A:  # "JSON"
        return None
    return json.loads(data[20:20 + n].decode("utf-8")), data[20 + n:]


def _write_glb(path, gltf, rest):
    import struct
    js = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    total = 12 + 8 + len(js) + len(rest)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<II", len(js), 0x4E4F534A))
        f.write(js)
        f.write(rest)


def import_gltf(path):
    """bpy.ops.import_scene.gltf, except for a skinned .glb under a mirrored root
    (GW2_MapToGltf = map_to_gltf_root(1), det -1): Blender 4.5's glTF importer
    decomposes the mirrored node matrices of such a rig wrongly (measured with
    the skinned probe: the raw import plays the clip mirrored, East moving -100
    instead of +100 and North turning toward +X instead of -X). So the root's
    matrix is taken out of a temporary copy beside the file (relative image URIs
    still resolve), the copy is imported, and the root object then gets the
    root matrix in Blender's frame, GLTF_TO_BLENDER R GLTF_TO_BLENDER^-1, as an
    object transform -- which Blender evaluates exactly; bake_objects() then
    takes it out of the armature (module docstring)."""
    parsed = _read_glb(path) if path.lower().endswith(".glb") else None
    root = None
    if parsed is not None and parsed[0].get("skins"):
        gltf = parsed[0]
        scenes = gltf.get("scenes") or []
        top = (scenes[gltf.get("scene", 0)].get("nodes") or []) if scenes else []
        for ni in top:
            node = gltf["nodes"][ni]
            m = node.get("matrix")
            if m and len(m) == 16:
                R = Matrix([[float(m[c * 4 + r]) for c in range(4)] for r in range(4)])
                if R.determinant() < 0:
                    root = (node.get("name"), R)
                    del node["matrix"]
                    break
    if root is None:
        bpy.ops.import_scene.gltf(filepath=path)
        return
    tmp = path[:-4] + TMP_SUFFIX
    before = set(o.name for o in bpy.data.objects)
    try:
        _write_glb(tmp, parsed[0], parsed[1])
        bpy.ops.import_scene.gltf(filepath=tmp)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)
    new = [o for o in bpy.data.objects if o.name not in before]
    name, R = root
    ob = next((o for o in new if o.parent is None and base_name(o.name) == name), None)
    if ob is None:
        ob = next((o for o in new if o.parent is None), None)
    if ob is not None:
        ob.matrix_basis = GLTF_TO_BLENDER @ R @ GLTF_TO_BLENDER.inverted() @ ob.matrix_basis
    bpy.context.view_layer.update()


def import_any(path):
    ext = os.path.splitext(path)[1].lower()
    if ext in (".glb", ".gltf"):
        import_gltf(path)
    elif ext == ".fbx":
        bpy.ops.import_scene.fbx(filepath=path)
    else:
        raise SystemExit("cannot import " + path)


def curves_of(action):
    # Blender 4.4+ slotted actions keep curves in layers/strips/channelbags;
    # action.fcurves still works through 4.5 for single-slot actions.
    try:
        fcs = list(action.fcurves)
    except AttributeError:
        fcs = []
    if fcs:
        return fcs
    for layer in getattr(action, "layers", []):
        for strip in layer.strips:
            for bag in getattr(strip, "channelbags", []):
                fcs.extend(bag.fcurves)
    return fcs


def assign_action(ob, action):
    ad = ob.animation_data or ob.animation_data_create()
    ad.action = action
    # Slotted actions (4.4+): a copied object's name matches no slot, so pick one.
    if hasattr(ad, "action_slot") and action is not None and ad.action_slot is None and len(action.slots):
        ad.action_slot = action.slots[0]


# ------------------------------------------------------------------ probe check --

def world_bounds(ob):
    pts = [ob.matrix_world @ Vector(c) for c in ob.bound_box]
    lo = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    hi = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    return lo, hi


def find_bar(objs, name):
    # FBX / glTF importers may suffix names (".001") or name the mesh, not the object.
    for o in objs:
        if o.type == 'MESH' and (o.name == name or o.name.startswith(name + ".") or o.data.name == name):
            return o
    return None


def fmt(v):
    return "(%.3f,%.3f,%.3f)" % tuple(round(c, 3) + 0.0 for c in v)  # no "-0.000"


def neg_scale(objs):
    return 1 if any(o.matrix_world.determinant() < 0 for o in objs) else 0


def inward_faces(ob, centre, me=None, matrix=None, centre_of=None):
    """Faces whose world-space winding normal, or any of whose corner (shading)
    normals, point into the box: a reflection applied without flipping the
    winding shows up here. `centre_of(polygon)` overrides `centre` per face."""
    m = matrix if matrix is not None else ob.matrix_world
    n3 = m.to_3x3().inverted_safe().transposed()
    # Under det < 0 a face's winding normal is the negated n3 image.
    flip = -1.0 if m.determinant() < 0 else 1.0
    me = me if me is not None else ob.data
    bad = 0
    for p in me.polygons:
        c = centre_of(p) if centre_of else centre
        out = m @ p.center - c
        if flip * (n3 @ p.normal).dot(out) <= 0:
            bad += 1
        # The shading (custom split) normals the FBX carries to Unity.
        for li in p.loop_indices:
            if (n3 @ me.corner_normals[li].vector).dot(out) <= 0:
                bad += 1
    return bad


def measure_probe(objs, origin):
    """world_probe.h's check rule on the probe's (baked) objects, measured from
    `origin`. Returns (ok, line, extents line or None)."""
    neg = neg_scale(objs)
    dirs, extents, fails = {}, {}, []
    for axis, name in PROBE_BARS.items():
        ob = find_bar(objs, name)
        if ob is None:
            dirs[axis] = Vector((0.0, 0.0, 0.0))
            fails.append(axis)
            continue
        lo, hi = world_bounds(ob)
        c = (lo + hi) * 0.5 - origin
        d = c.normalized() if c.length > 0 else c
        dirs[axis] = d
        want = Vector(PROBE_EXPECT[axis])
        size = hi - lo
        extents[axis] = abs(size.dot(want))
        if d.dot(want) <= 0.99:
            fails.append(axis)
        if inward_faces(ob, (lo + hi) * 0.5):
            fails.append(axis + "-winding")
    if not fails:
        unit = extents["up"]
        for axis, ratio in (("east", PROBE_LENGTHS[0]), ("north", PROBE_LENGTHS[1])):
            if unit <= 0 or abs(extents[axis] / unit - ratio) > 0.01 * ratio:
                fails.append(axis + "-length")
    line = "PROBE east=%s north=%s up=%s negScale=%d" % (fmt(dirs["east"]), fmt(dirs["north"]), fmt(dirs["up"]), neg)
    line += " OK" if not fails and neg == 0 else " FAIL " + ",".join(fails or ["negScale"])
    ext = ("PROBE_EXTENTS " + " ".join("%s=%.4f" % (k, v) for k, v in extents.items())) if extents else None
    return not fails and neg == 0, line, ext


def check_probe(path):
    """Imports the probe as the pipeline does and measures it (world_probe.h's
    check rule). A .glb is imported raw -- the reflected root leaves every
    object at det < 0, printed as PROBE_RAW -- and then gets bake_objects(),
    the same step --to-fbx and the importer apply, before it is measured."""
    empty_scene()
    import_any(path)
    bpy.context.view_layer.update()
    objs = list(bpy.context.scene.objects)
    root = next((o for o in objs if o.name in PROBE_ROOTS), None)
    origin = root.matrix_world.translation.copy() if root else Vector((0.0, 0.0, 0.0))
    if os.path.splitext(path)[1].lower() in (".glb", ".gltf"):
        print("PROBE_RAW negScale=%d objects=%d" % (neg_scale(objs), len(objs)))
        bake_objects(objs)
        bpy.context.view_layer.update()
        objs = list(bpy.context.scene.objects)
    ok, line, ext = measure_probe(objs, origin)
    print(line)
    if ext:
        print(ext)
    return ok


# ------------------------------------------------------------ skinned probe check --

def group_centres(ob, dg):
    """World-space centre of each vertex group's vertices on the evaluated
    (deformed) mesh; the evaluated mesh and its world matrix."""
    ev = ob.evaluated_get(dg)
    me = ev.to_mesh()
    m = ev.matrix_world.copy()
    names = {g.index: g.name for g in ob.vertex_groups}
    sums, counts, vgroup = {}, {}, {}
    for v in ob.data.vertices:
        if not v.groups:
            continue
        g = max(v.groups, key=lambda e: e.weight)
        n = names.get(g.group)
        vgroup[v.index] = n
        sums[n] = sums.get(n, Vector()) + m @ me.vertices[v.index].co
        counts[n] = counts.get(n, 0) + 1
    centres = {n: sums[n] / counts[n] for n in sums}
    return centres, me, m, vgroup, ev


def check_skinned_probe(path):
    """The skinned probe through the same steps as a model: a .glb gets
    bake_objects() (printed raw first as SKINNED_RAW); an .fbx is measured as
    Blender's FBX importer gives it. At the clip's first and last frame each
    bar's deformed centre must match SKINNED_EXPECT, every face and corner
    normal must point out of its bar, and no object may have det < 0."""
    empty_scene()
    import_any(path)
    bpy.context.view_layer.update()
    scene = bpy.context.scene
    is_glb = os.path.splitext(path)[1].lower() in (".glb", ".gltf")

    def measure(tag):
        objs = list(scene.objects)
        arm = next((o for o in objs if o.type == 'ARMATURE'), None)
        mesh = next((o for o in objs if o.type == 'MESH' and len(o.vertex_groups)), None)
        if arm is None or mesh is None:
            print("%s FAIL no armature or skinned mesh (objects: %s)" % (tag, ", ".join(o.name for o in objs)))
            return False
        act = arm.animation_data.action if arm.animation_data else None
        if act is None or "ProbeClip" not in act.name:
            act = next((a for a in bpy.data.actions if "ProbeClip" in a.name), None)
            if act is not None:
                assign_action(arm, act)
        if act is None:
            print("%s FAIL no ProbeClip action" % tag)
            return False
        f0, f1 = (int(round(f)) for f in act.frame_range)
        fails, parts = [], []
        for which, frame in ((0, f0), (1, f1)):
            scene.frame_set(frame)
            dg = bpy.context.evaluated_depsgraph_get()
            centres, me, m, vgroup, ev = group_centres(mesh, dg)
            for bar, want in SKINNED_EXPECT.items():
                got = centres.get(bar)
                parts.append("%s=%s" % (bar, fmt(got) if got is not None else "none"))
                if got is None or (got - Vector(want[which])).length > SKINNED_TOLERANCE:
                    fails.append("%s@%s" % (bar, "end" if which else "start"))
            loops = me.loops
            bad = inward_faces(mesh, None, me=me, matrix=m,
                               centre_of=lambda p: centres.get(vgroup.get(loops[p.loop_start].vertex_index), Vector()))
            if bad:
                fails.append("winding@%s=%d" % ("end" if which else "start", bad))
            ev.to_mesh_clear()
            if which == 0:
                parts.append("|")
        neg = neg_scale(objs)
        line = "%s frames=%d..%d %s negScale=%d" % (tag, f0, f1, " ".join(parts), neg)
        print(line + (" OK" if not fails else " FAIL " + ",".join(fails)))
        return not fails and neg == 0

    if is_glb:
        measure("SKINNED_RAW")
        bake_objects(list(scene.objects))
        bpy.context.view_layer.update()
    return measure("SKINNED_PROBE")


# ------------------------------------------------------------------- the bake --

LOADING_SCENE = "~Castlemist loading"   # sorts after any other: the glTF importer keeps its clip list on the first scene
BONE_SHAPES = "glTF_not_exported"       # the glTF importer's collection for its bone shapes


def apply_transforms(objs):
    # The shared-data copy step of castlemist_vrchat.py: transform_apply refuses
    # shared data, and the glTF importer shares one mesh between nodes that
    # instance the same glTF mesh. Applying a reflection also flips the winding.
    for o in objs:
        if o.type == 'MESH' and o.data.users > 1:
            o.data = o.data.copy()
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)


def unparent_keep(o):
    world = o.matrix_world.copy()
    o.parent = None
    o.matrix_world = world


def corner_vertices(me):
    """The vertex of each face corner, and the corners sorted by face, then vertex: an order that
    turning the faces round does not change."""
    vertex = np.empty(len(me.loops), np.int32)
    me.loops.foreach_get("vertex_index", vertex)
    size = np.empty(len(me.polygons), np.int32)
    me.polygons.foreach_get("loop_total", size)
    return vertex, np.lexsort((vertex, np.repeat(np.arange(len(size)), size)))


def corner_normals_of(o):
    """The world-space normal of each face corner of `o`, in corner_vertices' order."""
    out = np.empty(len(o.data.loops) * 3, np.float32)
    o.data.corner_normals.foreach_get("vector", out)
    # Rows: n M^-1 is the inverse transpose of M on n.
    out = out.reshape(-1, 3) @ np.array(o.matrix_world.to_3x3().inverted_safe(), np.float32)
    out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-20)
    return out[corner_vertices(o.data)[1]]


def set_corner_normals(me, normals):
    """Gives `me` the normals corner_normals_of read."""
    out = np.empty_like(normals)
    out[corner_vertices(me)[1]] = normals
    me.normals_split_custom_set(out)


def bake_meshes(meshes):
    """Every transform (the reflected GW2_MapToGltf root included) into the
    vertex data; no mesh is left with det < 0."""
    if not meshes:
        return
    mirrored = [o for o in meshes if o.matrix_world.determinant() < 0]
    # Blender keeps a custom normal relative to the faces around it, and the mirroring turns one that is
    # far from them the wrong way (dark patches). So they are read here and set again at the end.
    normals = [(o, corner_normals_of(o)) for o in meshes if o.data.has_custom_normals]
    for o in meshes:
        if o.parent is not None:
            unparent_keep(o)
    apply_transforms(meshes)
    # Blender 4.5's transform_apply moves the vertices through a reflection
    # but keeps the winding (measured by the Task 1 probe: every face
    # ends up pointing inward). Flip those meshes back.
    for o in mirrored:
        o.data.flip_normals()
    for o, own in normals:
        set_corner_normals(o.data, own)


_POSE_PATH = re.compile(r'^pose\.bones\["(.+)"\]\.(location|rotation_quaternion|rotation_euler|rotation_axis_angle)$')


def basis_factor(prop, idx, mirrored, s):
    """The factor F P F (F = diag(1, 1, -1) when mirrored) and the scale s put on
    one channel of a pose basis; see the module docstring."""
    neg = False
    if mirrored:
        neg = (prop == "location" and idx == 2) or (prop == "rotation_quaternion" and idx in (1, 2)) or \
              (prop == "rotation_euler" and idx in (0, 1)) or (prop == "rotation_axis_angle" and idx in (1, 2))
    f = -1.0 if neg else 1.0
    return f * s if prop == "location" else f


def bake_armature(arm, actions, converted):
    """Rebuilds `arm` at identity in its un-mirrored world frame (module
    docstring). `actions`: the actions that may drive it; each is converted once
    (`converted` holds the names already done). Its meshes must already be
    unparented and baked."""
    W = arm.matrix_world.copy()
    W3 = W.to_3x3()
    det = W3.determinant()
    s = abs(det) ** (1.0 / 3.0) if det != 0 else 1.0
    Q = W3 * (1.0 / s)
    mirrored = det < 0
    F = Matrix.Diagonal((1.0, 1.0, -1.0)) if mirrored else Matrix.Identity(3)
    arm.parent = None
    arm.matrix_parent_inverse = Matrix.Identity(4)
    arm.matrix_world = Matrix.Identity(4)
    bpy.context.view_layer.update()

    bpy.ops.object.select_all(action='DESELECT')
    arm.select_set(True)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode='EDIT')
    ebs = arm.data.edit_bones
    target = {}
    for eb in ebs:
        R = eb.matrix.to_3x3().normalized()
        target[eb.name] = (Q @ R @ F, W @ eb.head, eb.length * s)

    def depth(eb):
        d = 0
        while eb.parent is not None:
            eb, d = eb.parent, d + 1
        return d

    # Parents first: a connected child's head follows its parent's tail.
    for eb in sorted(ebs, key=depth):
        rot, head, length = target[eb.name]
        m = rot.to_4x4()
        m.translation = head
        eb.matrix = m
        eb.length = length
    bpy.ops.object.mode_set(mode='OBJECT')

    bones = set(b.name for b in arm.data.bones)
    for act in actions:
        if act is None or act.name in converted:
            continue
        curves = [fc for fc in curves_of(act) if _POSE_PATH.match(fc.data_path)]
        if not any(_POSE_PATH.match(fc.data_path).group(1) in bones for fc in curves):
            continue
        converted.add(act.name)
        for fc in curves:
            mt = _POSE_PATH.match(fc.data_path)
            f = basis_factor(mt.group(2), fc.array_index, mirrored, s)
            if f == 1.0:
                continue
            for kp in fc.keyframe_points:
                kp.co.y *= f
                kp.handle_left.y *= f
                kp.handle_right.y *= f
            fc.update()
    for pb in arm.pose.bones:
        for prop in ("location", "rotation_quaternion", "rotation_euler", "rotation_axis_angle"):
            v = list(getattr(pb, prop))
            setattr(pb, prop, [c * basis_factor(prop, i, mirrored, s) for i, c in enumerate(v)])


def owning_armature(o):
    p = o.parent
    while p is not None:
        if p.type == 'ARMATURE':
            return p
        p = p.parent
    for m in o.modifiers:
        if m.type == 'ARMATURE' and m.object is not None:
            return m.object
    return None


def leave_collections(o):
    """Takes `o` out of its collections. Blender's users_collection goes through every collection there is, so
    first where an import puts an object; only another collection is still a user of it then."""
    here = bpy.context.scene.collection
    for c in [here] + list(here.children):
        if o.name in c.objects:
            c.objects.unlink(o)
    if o.users:
        for c in list(o.users_collection):
            c.objects.unlink(o)


def discard(objs):
    """Removes objects that only collections hold and nothing is parented to. Blender's own way (do_unlink) goes
    through all data for the users of each one, which takes longer with every model that is loaded."""
    if not objs:
        return
    for o in objs:
        leave_collections(o)
    bpy.context.view_layer.update()   # the scene forgets them before they go
    for o in objs:
        bpy.data.objects.remove(o, do_unlink=o.users > 0)


def bake_objects(objs, actions=None):
    """After a .glb import of `objs`: no object is left with det < 0 (module
    docstring). Meshes are baked; armatures rebuilt at identity, with their
    meshes parented back as before (to the armature, or to the same bone);
    empties and the glTF importer's bone shapes are removed. `actions`: the
    actions the import created (default: all). Returns the armatures."""
    names = [o.name for o in objs if o.name in bpy.data.objects]

    def alive():
        return [bpy.data.objects[n] for n in names if n in bpy.data.objects]

    objs = alive()
    # The glTF importer's bone display shapes (collection glTF_not_exported).
    shapes = set()
    for o in objs:
        if o.type == 'ARMATURE':
            for pb in o.pose.bones:
                if pb.custom_shape is not None:
                    shapes.add(pb.custom_shape.name)
                    pb.custom_shape = None
    discard([bpy.data.objects[n] for n in shapes])
    junk = bpy.data.collections.get(BONE_SHAPES)
    if junk is not None and not junk.objects and bpy.context.scene.name != LOADING_SCENE:   # there the next import uses it
        bpy.data.collections.remove(junk)
    names = [n for n in names if n not in shapes]
    objs = alive()

    arms = [o for o in objs if o.type == 'ARMATURE']
    meshes = [o for o in objs if o.type == 'MESH']
    for o in objs:
        if o.type != 'ARMATURE' and o.animation_data and o.animation_data.action:
            print("BAKE_WARN object animation on %s is not converted" % o.name)
    links = {}
    for o in meshes:
        a = owning_armature(o)
        if a is not None:
            bone = o.parent_bone if (o.parent == a and o.parent_type == 'BONE') else ""
            links[o.name] = (a, bone)
    bake_meshes(meshes)
    if actions is None:
        actions = list(bpy.data.actions)
    converted = set()
    for a in arms:
        bake_armature(a, actions, converted)
    bpy.context.view_layer.update()
    for o in meshes:
        if o.name not in links:
            continue
        a, bone = links[o.name]
        if bone:
            # Bone parenting is relative to the bone's rest tail: place it at rest.
            a.data.pose_position = 'REST'
            bpy.context.view_layer.update()
            o.parent = a
            o.parent_type = 'BONE'
            o.parent_bone = bone
            o.matrix_parent_inverse = Matrix.Identity(4)
            bpy.context.view_layer.update()
            o.matrix_world = Matrix.Identity(4)
            a.data.pose_position = 'POSE'
        else:
            o.parent = a
            o.parent_type = 'OBJECT'
            o.matrix_parent_inverse = Matrix.Identity(4)
            o.matrix_world = Matrix.Identity(4)
    empties = [o for o in alive() if o.type == 'EMPTY']
    for c in alive():
        if c.parent in empties:
            unparent_keep(c)
    discard(empties)
    bpy.context.view_layer.update()
    return arms


# ------------------------------------------------------------------ glb -> fbx --

FBX_TMP_SUFFIX = "%s%d.fbx" % (TMP_MARK, os.getpid())


def glb_to_fbx(src, out):
    """Writes <out> through a temporary file and a rename, so a killed or failed
    Blender never leaves a truncated .fbx newer than its .glb (review M3)."""
    tmp = out[:-4] + FBX_TMP_SUFFIX
    try:
        _glb_to_fbx(src, tmp)
        validate_fbx_image_links(tmp)
        os.replace(tmp, out)
    finally:
        if os.path.exists(tmp):
            os.remove(tmp)


def validate_fbx_image_links(path):
    """Read the links actually written by the exporter. A directory is not an image."""
    root, _version = parse_fbx.parse(path)
    objects = next(e for e in root.elems if e.id == b"Objects")
    links = set()
    for obj in objects.elems:
        if obj.id not in (b"Texture", b"Video"):
            continue
        fields = {e.id: e.props[0] for e in obj.elems
                  if e.id in (b"RelativeFilename", b"FileName", b"Filename")}
        relative = fields.get(b"RelativeFilename")
        link = relative or fields.get(b"FileName") or fields.get(b"Filename")
        if not link:
            raise ValueError("FBX image has no file path")
        image = os.path.normpath(os.path.join(os.path.dirname(path), os.fsdecode(link)))
        if not os.path.isfile(image):
            raise ValueError("FBX image is missing or is a folder: " + image)
        links.add(os.path.normcase(image))
    return len(links)


def externalize_packed_images(src):
    # The glTF importer packs embedded images with no file path. Give those
    # images a real file so the FBX has links that also work outside Blender.
    folder = os.path.join(os.path.dirname(src), "FBX_Images")
    for image in bpy.data.images:
        if not image.packed_file:
            continue
        data = image.packed_file.data
        name = hashlib.sha256(data).hexdigest() + "." + image.file_format.lower()
        os.makedirs(folder, exist_ok=True)
        path = os.path.join(folder, name)
        if not os.path.isfile(path):
            tmp = path + TMP_MARK + str(os.getpid())
            try:
                with open(tmp, "wb") as f:
                    f.write(data)
                os.replace(tmp, path)
            finally:
                if os.path.exists(tmp):
                    os.remove(tmp)
        image.filepath_raw = path


def _glb_to_fbx(src, out):
    empty_scene()
    import_gltf(src)
    bake_objects(list(bpy.context.scene.objects))
    externalize_packed_images(src)
    bpy.ops.export_scene.fbx(
        filepath=out,
        use_selection=False,
        use_custom_props=True,  # what each body part is, and the armor over it
        object_types={'ARMATURE', 'MESH'},
        apply_scale_options='FBX_SCALE_ALL',
        apply_unit_scale=True,
        axis_forward=FBX_AXIS_FORWARD,
        axis_up=FBX_AXIS_UP,
        bake_space_transform=False,   # armatures are at identity after the bake
        add_leaf_bones=False,
        primary_bone_axis='Y',
        secondary_bone_axis='X',
        use_armature_deform_only=False,
        use_mesh_modifiers=False,
        mesh_smooth_type='FACE',
        colors_type='LINEAR',   # GW2 vertex colours are effect parameters: as stored, not sRGB-encoded
        bake_anim=True,
        bake_anim_use_all_actions=True,
        bake_anim_use_nla_strips=False,
        bake_anim_force_startend_keying=True,
        bake_anim_simplify_factor=0.0,
        path_mode='RELATIVE',   # W8: textures stay where they are, by relative path
        embed_textures=False,
    )


def show_count(done, total):
    """How many files are done, for Castlemist's window (ripper::read_blender_line)."""
    print("CM_COUNT", done, total, "files", flush=True)


def to_fbx(export_dir):
    t0 = time.time()
    done = skipped = failed = 0
    todo = [(dirpath, sorted(f for f in files if f.lower().endswith(".glb") and TMP_MARK not in f))   # no process's temporary file
            for dirpath, _dirs, files in os.walk(export_dir)]
    total = sum(len(files) for _dirpath, files in todo)
    for dirpath, files in todo:
        for f in files:
            show_count(done + skipped + failed, total)
            src = os.path.join(dirpath, f)
            out = os.path.splitext(src)[0] + ".fbx"
            try:
                if os.path.isfile(out) and os.path.getmtime(out) >= os.path.getmtime(src):
                    try:
                        validate_fbx_image_links(out)
                    except Exception as e:
                        print("TO_FBX_RETRY %s: %s" % (out, e))
                    else:
                        skipped += 1
                        continue
                glb_to_fbx(src, out)
                done += 1
            except Exception as e:  # one bad file never stops the session
                failed += 1
                print("TO_FBX_FAIL %s: %s: %s" % (src, type(e).__name__, e))
    show_count(total, total)
    print("TO_FBX converted=%d skipped=%d failed=%d seconds=%.1f" % (done, skipped, failed, time.time() - t0))
    n = set_manifest_fbx(export_dir)
    if n is not None:
        print("TO_FBX_MANIFEST fbxSet=%d" % n)
    return failed == 0


def to_fbx_file(src):
    """One named .glb to the .fbx beside it (--to-fbx-file)."""
    try:
        if not src.lower().endswith(".glb") or not os.path.isfile(src):
            raise ValueError("not a .glb file")
        glb_to_fbx(src, os.path.splitext(src)[0] + ".fbx")
        print("TO_FBX_FILE %s" % src)
        return True
    except Exception as e:
        print("TO_FBX_FAIL %s: %s: %s" % (src, type(e).__name__, e))
        return False


def set_manifest_fbx(export_dir):
    """The manifest's fbx fields, as exportgltf::set_manifest_fbx (world_manifest.cpp)
    sets them: on every cell, model and the frameProbe with a glb, the .fbx beside
    it when that file exists, else null. Written to manifest.json.tmp, then
    renamed. Returns the number set, or None when there is no castlemist world
    manifest (review I3: --to-fbx alone is enough for the Unity importer)."""
    path = os.path.join(export_dir, "manifest.json")
    try:
        with open(path, "rb") as f:
            man = json.loads(f.read().decode("utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(man, dict) or man.get("format") != "castlemist-world":
        return None
    n = 0

    def fill(block):
        nonlocal n
        if not isinstance(block, dict) or not isinstance(block.get("glb"), str):
            return
        rel = os.path.splitext(block["glb"])[0] + ".fbx"
        if os.path.isfile(os.path.join(export_dir, rel)):
            block["fbx"] = rel.replace("\\", "/")
            n += 1
        else:
            block["fbx"] = None

    for key in ("cells", "models"):
        for b in man.get(key) or []:
            fill(b)
    fill(man.get("frameProbe"))
    tmp = path + ".tmp"
    try:
        with open(tmp, "wb") as f:
            f.write((json.dumps(man, indent=2, ensure_ascii=False) + "\n").encode("utf-8"))
        os.replace(tmp, path)
    except OSError as e:
        print("TO_FBX_MANIFEST_FAIL %s: %s" % (path, e))
        if os.path.exists(tmp):
            os.remove(tmp)
        return None
    return n


# -------------------------------------------------------------------- import --

def new_collection(name, parent):
    c = bpy.data.collections.new(name)
    parent.children.link(c)
    return c


def layer_collection(col, lc=None):
    lc = lc or bpy.context.view_layer.layer_collection
    if lc.collection == col:
        return lc
    for ch in lc.children:
        r = layer_collection(col, ch)
        if r is not None:
            return r
    return None


def move_to(o, col):
    leave_collections(o)
    col.objects.link(o)


def alive(names):
    return [bpy.data.objects[n] for n in names if n in bpy.data.objects]


def hide_stand_ins(col, names, models_col):
    """Takes the objects named in `names` out of a model's collection: they stay in the file, in no
    collection's instances. Returns the count."""
    gone = [o for o in col.objects if o.type == 'MESH' and base_name(o.name) in names]
    if not gone:
        return 0
    far = new_collection(col.name + " far", models_col)
    far.hide_render = far.hide_viewport = True
    for o in gone:
        move_to(o, far)
    return len(gone)


def show_parts(objs, hidden):
    for o in objs:
        if o.type == 'MESH':
            off = o.get(PART_NAME, base_name(o.name)) in hidden
            o.hide_render = o.hide_viewport = off
            if PART_NAME not in o:
                o[PART_NAME] = base_name(o.name)


@contextlib.contextmanager
def quick_helper_removal():
    """Blender's glTF importer makes a helper object per mesh and removes it again, which goes through all data
    for its users (at the end of map 191265 half of an import's time). It has none: here it goes without that."""
    try:
        from io_scene_gltf2.blender.imp import mesh as importer
        own = importer.bpy
    except (ImportError, AttributeError):   # another version's importer: as it is
        yield
        return

    class Objects:
        def __getattr__(self, name):
            return getattr(own.data.objects, name)

        def __getitem__(self, name):
            return own.data.objects[name]

        def remove(self, ob, **how):
            own.data.objects.remove(ob, **(how or {"do_unlink": ob.users > 0}))

    class Data:
        objects = Objects()

        def __getattr__(self, name):
            return getattr(own.data, name)

    class Bpy:
        data = Data()

        def __getattr__(self, name):
            return getattr(own, name)

    importer.bpy = Bpy()
    try:
        yield
    finally:
        importer.bpy = own


def import_glb(path):
    """Imports into the scene's own collection; returns (object names, actions) it created."""
    before_o = set(o.name for o in bpy.data.objects)
    before_a = set(a.name for a in bpy.data.actions)
    bpy.context.view_layer.active_layer_collection = bpy.context.view_layer.layer_collection
    with quick_helper_removal():
        import_gltf(path)
    names = [o.name for o in bpy.data.objects if o.name not in before_o]
    acts = [a for a in bpy.data.actions if a.name not in before_a]
    return names, acts


def image_nodes_of(mat):
    if mat is None or not mat.use_nodes or mat.node_tree is None:
        return []
    return [n for n in mat.node_tree.nodes if n.type == 'TEX_IMAGE' and n.image is not None]


def image_ok(img):
    path = bpy.path.abspath(img.filepath) if img.filepath else ""
    return (img.packed_file is not None or os.path.isfile(path)) and img.size[0] > 0 and img.size[1] > 0


def materials_of(objs):
    mats = []
    for o in objs:
        if o.type == 'MESH':
            for m in o.data.materials:
                if m is not None and m not in mats:
                    mats.append(m)
    return mats


def base_color_images(mat):
    """Image nodes upstream of the Principled BSDF's Base Color (else every image node)."""
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED'), None)
    if bsdf is None:
        return image_nodes_of(mat)
    found, seen, stack = [], set(), [bsdf.inputs["Base Color"]]
    while stack:
        sock = stack.pop()
        for link in sock.links:
            n = link.from_node
            if n.name in seen:
                continue
            seen.add(n.name)
            if n.type == 'TEX_IMAGE':
                found.append(n)
            stack.extend(i for i in n.inputs if i.is_linked)
    return found or image_nodes_of(mat)


def add_uv_scroll(mat, uv_index, scroll, uv_name, scene):
    """A Mapping node before each base-colour image, its Location driven by
    frame / fps * scroll. glTF V is flipped in Blender's UVs, so V scrolls
    with the opposite sign. Returns the count of nodes driven."""
    nt = mat.node_tree
    n_done = 0
    for img in base_color_images(mat):
        vec = img.inputs["Vector"]
        src = vec.links[0].from_socket if vec.is_linked else None
        if src is not None and src.node.type == 'MAPPING':
            mapping = src.node
        else:
            mapping = nt.nodes.new('ShaderNodeMapping')
            mapping.vector_type = 'POINT'
            mapping.location = (img.location.x - 200, img.location.y)
            if src is None:
                uv = nt.nodes.new('ShaderNodeUVMap')
                uv.uv_map = uv_name
                uv.location = (mapping.location.x - 200, mapping.location.y)
                src = uv.outputs["UV"]
            nt.links.new(src, mapping.inputs["Vector"])
            nt.links.new(mapping.outputs["Vector"], vec)
        loc = mapping.inputs["Location"]
        for axis, rate in ((0, float(scroll[0])), (1, -float(scroll[1]))):
            fc = loc.driver_add("default_value", axis)
            drv = fc.driver
            drv.type = 'SCRIPTED'
            var = drv.variables.new()
            var.name = "fps"
            var.type = 'SINGLE_PROP'
            var.targets[0].id_type = 'SCENE'
            var.targets[0].id = scene
            var.targets[0].data_path = "render.fps"
            drv.expression = "frame / fps * (%r)" % rate
        mapping["castlemist_uv_scroll"] = [float(scroll[0]), float(scroll[1])]
        mapping["castlemist_uv_index"] = int(uv_index)
        n_done += 1
    return n_done


def make_dark_decal(mat):
    # EEVEE Legacy's blend_method; 4.2+ maps it onto surface_render_method.
    try:
        mat.blend_method = 'BLEND'
    except (AttributeError, TypeError):
        pass
    if hasattr(mat, "surface_render_method"):
        mat.surface_render_method = 'BLENDED'


SPACE_COPIES = {}   # (file, colour space) -> the name of the image that reads it so
LAYER_COLOUR = "Placement colour (layer)"   # the multiply on each layer that takes instances[].color


def image_in_space(path, space):
    """The image of `path` read as `space`; its own copy, as the space is the image's in Blender."""
    img = bpy.data.images.load(path, check_existing=True)
    if img.users == 0 or img.colorspace_settings.name == space:
        img.colorspace_settings.name = space
        img.alpha_mode = "CHANNEL_PACKED"   # as the glTF importer: alpha is data, not see-through
        return img
    img = bpy.data.images.get(SPACE_COPIES.get((os.path.normcase(os.path.abspath(path)), space), ""))
    if img is not None:
        return img
    img = bpy.data.images.load(path, check_existing=False)
    SPACE_COPIES[(os.path.normcase(os.path.abspath(path)), space)] = img.name
    img.alpha_mode = "CHANNEL_PACKED"   # as the glTF importer: alpha is data, not see-through
    img.colorspace_settings.name = space
    return img


def add_color_layers(mat, layers, uv_names, export_dir):
    """The material's other colour textures over its first one (models[].colorLayers), as its GW2 shader
    adds them up: in the stored numbers, then to linear. False when it cannot (nothing is changed)."""
    nt = mat.node_tree if mat.use_nodes else None
    bsdf = next((n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED'), None) if nt else None
    base = bsdf.inputs["Base Color"] if bsdf else None
    if base is None or not base.is_linked:
        return False
    entries = [e for l in layers for e in [l] + l["weight"] + l["multiply"]]
    if any(e["uv"] >= len(uv_names) or not os.path.isfile(os.path.join(export_dir, "textures", "%d.png" % e["texture"]))
           for e in entries):
        return False
    old = base_color_images(mat)
    x0, y0 = bsdf.location.x - 1500, bsdf.location.y + 900
    count = [0]

    def node(kind, col, **attrs):
        n = nt.nodes.new(kind)
        for k, v in attrs.items():
            setattr(n, k, v)
        count[0] += 1
        n.location = (x0 + col * 200, y0 - 60 * count[0])
        return n

    def math(op, a, b, c=None, clamp=False):
        n = node('ShaderNodeMath', 3, operation=op, use_clamp=clamp)
        for i, v in enumerate((a, b, c)):
            if v is None:
                continue
            if isinstance(v, (int, float)):
                n.inputs[i].default_value = v
            else:
                nt.links.new(v, n.inputs[i])
        return n.outputs[0]

    def vec(op, a, *consts):
        n = node('ShaderNodeVectorMath', 4, operation=op)
        nt.links.new(a, n.inputs[0])
        for i, v in enumerate(consts):
            if isinstance(v, tuple):
                n.inputs[i + 1].default_value = v
            else:
                nt.links.new(v, n.inputs[i + 1])
        return n

    made = {}

    def image(e, scroll_from=None):
        by = float(e.get("uvScale", 1.0))
        at = (e["texture"], e["uv"], by, scroll_from is not None)
        if at not in made:
            n = node('ShaderNodeTexImage', 1)
            n.image = image_in_space(os.path.join(export_dir, "textures", "%d.png" % e["texture"]), "Non-Color")
            if scroll_from is not None and scroll_from.inputs["Vector"].is_linked:
                nt.links.new(scroll_from.inputs["Vector"].links[0].from_socket, n.inputs["Vector"])
            else:
                uv = node('ShaderNodeUVMap', 0, uv_map=uv_names[e["uv"]])
                nt.links.new(uv.outputs["UV"], n.inputs["Vector"])
            if by != 1.0:   # Blender's V is 1 - V
                scale = node('ShaderNodeMapping', 0)
                scale.inputs["Scale"].default_value = (by, by, 1.0)
                scale.inputs["Location"].default_value = (0.0, 1.0 - by, 0.0)
                nt.links.new(n.inputs["Vector"].links[0].from_socket, scale.inputs["Vector"])
                nt.links.new(scale.outputs["Vector"], n.inputs["Vector"])
            made[at] = n
        return made[at]

    def channel(e):
        n = image(e)
        if e["channel"] == "a":
            return n.outputs["Alpha"]
        sep = node('ShaderNodeSeparateXYZ', 2)
        nt.links.new(n.outputs["Color"], sep.inputs[0])
        return sep.outputs["rgb".index(e["channel"])]

    curves = {"2x": (2, 0), "x": (1, 0), "1-x": (-1, 1), "2x-1": (2, -1), "2-2x": (-2, 2)}
    colour = None
    for l in layers:
        first = colour is None
        rgb = image(l, old[0] if first and old else None).outputs["Color"]
        if l.get("color"):
            rgb = vec('MULTIPLY', rgb, tuple(l["color"])).outputs[0]
        for m in l["multiply"]:
            f = m["fade"]
            by = vec('MULTIPLY_ADD', image(m).outputs["Color"], (2 * f,) * 3, (1 - f,) * 3).outputs[0]
            rgb = vec('MULTIPLY', rgb, by).outputs[0]
        if l.get("placementColor"):
            n = vec('MULTIPLY', rgb, (1.0, 1.0, 1.0))
            n.label = LAYER_COLOUR
            rgb = n.outputs[0]
        if first:
            colour = rgb
            continue
        w = None
        for e in l["weight"]:
            k, add = curves[e["curve"]]
            f = math('MULTIPLY_ADD', channel(e), k, add, clamp=True)
            w = f if w is None else math('MULTIPLY', w, f)
        if l.get("upFall"):   # snow and the like: only where the surface faces up
            geo, sep = node('ShaderNodeNewGeometry', 1), node('ShaderNodeSeparateXYZ', 2)
            nt.links.new(geo.outputs["Normal"], sep.inputs[0])
            half = math('MULTIPLY_ADD', sep.outputs[2], 0.5, 0.5)
            up = node('ShaderNodeMapRange', 3, interpolation_type='SMOOTHSTEP')
            nt.links.new(math('MULTIPLY', half, half), up.inputs["Value"])
            up.inputs["From Min"].default_value = l["upFall"][0]
            up.inputs["From Max"].default_value = max(l["upFall"][1], l["upFall"][0] + 1e-5)
            w = up.outputs[0] if w is None else math('MULTIPLY', w, up.outputs[0])
        if l.get("strength") is not None:
            w = math('MULTIPLY', w, float(l["strength"]), clamp=True)
        mix = node('ShaderNodeMix', 5, data_type='RGBA')   # sockets: 0 the factor, 6 and 7 the colours
        nt.links.new(w, mix.inputs[0])
        nt.links.new(colour, mix.inputs[6])
        nt.links.new(rgb, mix.inputs[7])
        colour = mix.outputs[2]
    gamma = node('ShaderNodeGamma', 6)
    gamma.inputs["Gamma"].default_value = 2.2
    nt.links.new(colour, gamma.inputs["Color"])
    nt.links.new(gamma.outputs["Color"], base)
    mat["castlemist_color_layers"] = len(layers)
    return True


MATERIAL_KEY = "castlemistMaterialKey"   # glTF material extras (Task 15d): the material's content key
PART_NAME = "castlemist_part"   # an object's mesh name in the export, for its copies
TAKES_COLOR = "castlemist_placement_color"   # set on the materials instances[].color tints (models[].colorMaterials)
MATERIAL_VARIANT = "castlemist_variant"   # set on the one Blender material kept per variant


def material_variant(key, name, dark_names, scrolls):
    """What one shared Blender material is (Task 15d): the key, and the dark decal and uvScroll the
    manifest gives that material's name in this model, which the import applies on top (as
    validate_manifest.py material_variant and the Unity importer)."""
    sc = scrolls.get(name)
    tail = ""
    if name in dark_names:
        tail += "|dark"
    if sc is not None:
        tail += "|scroll:%d:%r:%r" % (int(sc.get("uvIndex", 0)), float(sc["scroll"][0]), float(sc["scroll"][1]))
    return key + tail


def share_materials(objs, shared, dark_names, scrolls, names):
    """Task 15d: every material of `objs` (a model's LOD0 and LOD objects) with a key whose variant
    is already in `shared` is replaced by that one in every slot, and removed; the others are
    registered, tagged with their variant and named by the manifest's table (`names`: key -> the
    most common name). Returns (kept materials, replaced count)."""
    kept, replaced = [], 0
    for mat in materials_of(objs):
        key = mat.get(MATERIAL_KEY)
        if not isinstance(key, str) or not key:
            kept.append(mat)   # an export before Task 15d: one material per model, as before
            continue
        variant = material_variant(key, base_name(mat.name), dark_names, scrolls)
        have = shared.get(variant)
        if have is None:
            shared[variant] = mat
            mat[MATERIAL_VARIANT] = variant
            kept.append(mat)
            continue
        for o in objs:
            if o.type != 'MESH':
                continue
            for i, m in enumerate(o.data.materials):
                if m == mat:
                    o.data.materials[i] = have
        replaced += 1
        if mat.users == 0:
            bpy.data.materials.remove(mat, do_unlink=False)   # no users: no search through all data for them
    return kept, replaced


def name_shared(kept, names):
    """The kept keyed materials get the manifest table's name (after the per-name switches ran)."""
    for mat in kept:
        key = mat.get(MATERIAL_KEY)
        if isinstance(key, str) and names.get(key) and base_name(mat.name) != names[key]:
            mat.name = names[key]


def loop_action(act):
    for fc in curves_of(act):
        if not any(m.type == 'CYCLES' for m in fc.modifiers):
            fc.modifiers.new('CYCLES')


class ModelEntry:
    def __init__(self, index, file_id, col, actions):
        self.index, self.file_id, self.col, self.actions = index, file_id, col, actions
        self.clip_cols = {}
        self.lod_cols = {}      # level -> collection of its LOD meshes (Task 15b)
        self.lod_levels = 1     # models[].lods.levels
        self.swappable = {}     # material key -> {blit name: the fileId it replaces} (materials.json "blit")
        self.hidden = {}        # clip name ("" = none) -> the parts it hides (models[].hiddenParts)
        self.swap_cols = {}     # (clip collection, swaps) -> its collection with other textures


def copy_collection(src, name, parent):
    """A collection with copies of `src`'s objects (data shared), parented and
    skinned to each other as in `src`. Returns (collection, the copies)."""
    col = new_collection(name, parent)
    copies = {}
    for o in src.objects:
        c = o.copy()
        col.objects.link(c)
        copies[o.name] = c
    for name, c in copies.items():
        o = bpy.data.objects[name]
        if o.parent is not None and o.parent.name in copies:
            c.parent = copies[o.parent.name]
            c.matrix_parent_inverse = o.matrix_parent_inverse.copy()
        for m in c.modifiers:
            if m.type == 'ARMATURE' and m.object is not None and m.object.name in copies:
                m.object = copies[m.object.name]
    return col, list(copies.values())


# prp2 blitTextures by index (castlemist/world/prop_swaps.h kPropBlitSlots, PropBlits.cs SlotNames)
BLIT_SLOTS = ("propmata", "propmatb", "propmatc", "propmatd", "proplod", "propmate", "propmatf")


def read_swappable(export_dir, model):
    """{material key: {blit name: fileId}} from the model's materials.json; {} without one."""
    path = os.path.join(export_dir, model.get("materials") or "")
    if not os.path.isfile(path):
        return {}
    try:
        with open(path, "rb") as f:
            doc = json.loads(f.read().decode("utf-8"))
    except (OSError, ValueError):
        return {}
    out = {}
    for e in doc.get("materials") or []:
        if isinstance(e, dict) and e.get("key") and e.get("blit"):
            out.setdefault(e["key"], {}).update(e["blit"])
    return out


def swaps_of(mat, entry, blit, export_dir, missing):
    """The placement's swaps that change `mat`: ((the image's file, the file for it), ...), both as
    names in textures/. A file that is not in the export keeps the model's own and is noted."""
    names = entry.swappable.get(mat.get(MATERIAL_KEY)) or {}
    used = {os.path.basename(bpy.path.abspath(n.image.filepath)) for n in image_nodes_of(mat)}
    out = set()
    for k, to in enumerate(blit[:len(BLIT_SLOTS)]):
        own = names.get(BLIT_SLOTS[k])
        if not to or not own or own == to or "%d.png" % own not in used:
            continue
        if not os.path.isfile(os.path.join(export_dir, "textures", "%d.png" % to)):
            missing.add(to)
            continue
        out.add(("%d.png" % own, "%d.png" % to))
    return tuple(sorted(out))


def swap_material(mat, swaps, variants, export_dir):
    """One copy of `mat` per set of swaps, its image nodes on the other files; the images are shared."""
    key = (mat.name, swaps)
    if key not in variants:
        v = mat.copy()
        v.name = "%s swap %s" % (mat.name, " ".join(os.path.splitext(b)[0] for _a, b in swaps))
        if isinstance(mat.get(MATERIAL_VARIANT), str):
            v[MATERIAL_VARIANT] = mat[MATERIAL_VARIANT] + "|swap:" + ",".join("%s=%s" % s for s in swaps)
        to = dict(swaps)
        for n in image_nodes_of(v):
            f = to.get(os.path.basename(bpy.path.abspath(n.image.filepath)))
            if f is None:
                continue
            space = n.image.colorspace_settings.name
            n.image = image_in_space(os.path.join(export_dir, "textures", f), space)
        variants[key] = v
    return variants[key]


def swap_collection(entry, col, blit, models_col, variants, export_dir, missing):
    """`col` (the model's, or a clip's) with the textures of one placement (instances[].blit): copies of
    the objects that share their meshes and carry the other materials on the object. One per set of
    swaps that count; `col` itself when none does."""
    per_mat = {m.name: swaps_of(m, entry, blit, export_dir, missing) for m in materials_of(col.objects)}
    key = (col.name, tuple(sorted((n, s) for n, s in per_mat.items() if s)))
    if not key[1]:
        return col
    if key not in entry.swap_cols:
        out, copies = copy_collection(col, "%s swap%d" % (col.name, len(entry.swap_cols) + 1), models_col)
        for o in copies:
            if o.type != 'MESH':
                continue
            for slot in o.material_slots:
                mat = slot.material
                if mat is not None and per_mat.get(mat.name):
                    slot.link = 'OBJECT'
                    slot.material = swap_material(mat, per_mat[mat.name], variants, export_dir)
        entry.swap_cols[key] = out
    return entry.swap_cols[key]


def placed_tint(color):
    """instances[].color (as stored: B, G, R, A) as what the shaders multiply the texture by, x 2 of it,
    in linear: 0x80 changes nothing."""
    return tuple((c / 255.0 * 2.0) ** 2.2 for c in (color[2], color[1], color[0]))


def tint_material(mat, tint, variants):
    """One copy of `mat` per colour, with a multiply before its base colour and its glow."""
    key = (mat.name, "tint", tuple(round(c, 4) for c in tint))
    if key not in variants:
        v = mat.copy()
        v.name = "%s tint %.2f %.2f %.2f" % ((mat.name,) + key[2])
        if isinstance(mat.get(MATERIAL_VARIANT), str):
            v[MATERIAL_VARIANT] = mat[MATERIAL_VARIANT] + "|tint:%s,%s,%s" % key[2]
        nt = v.node_tree
        own = [n for n in nt.nodes if n.label == LAYER_COLOUR]
        for n in own:   # a layered material: only on the layers that take it, in stored numbers
            n.inputs[1].default_value = tuple(c ** (1 / 2.2) for c in tint)
        for bsdf in [n for n in nt.nodes if n.type in ('BSDF_PRINCIPLED', 'EMISSION')]:
            if own or mat.get("castlemist_color_layers"):
                break
            for name in ("Base Color", "Emission Color", "Color"):
                sock = bsdf.inputs.get(name)
                if sock is None:
                    continue
                if not sock.is_linked:
                    c = sock.default_value
                    sock.default_value = (c[0] * tint[0], c[1] * tint[1], c[2] * tint[2], c[3])
                    continue
                mul = nt.nodes.new('ShaderNodeVectorMath')
                mul.operation = 'MULTIPLY'
                mul.label = "Placement colour"
                mul.location = (bsdf.location.x - 180, bsdf.location.y)
                mul.inputs[1].default_value = tint
                nt.links.new(sock.links[0].from_socket, mul.inputs[0])
                nt.links.new(mul.outputs[0], sock)
        variants[key] = v
    return variants[key]


def tint_collection(entry, col, color, models_col, variants):
    """`col` with one placement's colour (instances[].color) on the materials that take one; `col`
    itself when none does."""
    if not any(m.get(TAKES_COLOR) for m in materials_of(col.objects) + slot_materials(col.objects)):
        return col
    key = (col.name, "tint", tuple(color))
    if key not in entry.swap_cols:
        out, copies = copy_collection(col, "%s tint%d" % (col.name, len(entry.swap_cols) + 1), models_col)
        tint = placed_tint(color)
        for o in copies:
            if o.type != 'MESH':
                continue
            for slot in o.material_slots:
                mat = slot.material
                if mat is not None and mat.use_nodes and mat.get(TAKES_COLOR):
                    slot.link = 'OBJECT'
                    slot.material = tint_material(mat, tint, variants)
        entry.swap_cols[key] = out
    return entry.swap_cols[key]


def slot_materials(objs):
    return [s.material for o in objs if o.type == 'MESH' for s in o.material_slots if s.material is not None]


def clip_collection(entry, clip, models_col, warnings):
    """`<fileId>_<clip>`: a copy of the model's objects (data shared) whose
    armature plays that clip, looping."""
    if clip in entry.clip_cols:
        return entry.clip_cols[clip]
    act = entry.actions.get(clip)
    arms = [o for o in entry.col.objects if o.type == 'ARMATURE']
    if act is None or not arms:
        warnings.append("model %d: clip %s not found; its instances are static" % (entry.file_id, clip))
        entry.clip_cols[clip] = entry.col
        return entry.col
    col, copies = copy_collection(entry.col, "%d_%s" % (entry.file_id, clip), models_col)
    show_parts(copies, entry.hidden.get(clip) or ())
    for c in copies:
        if c.type == 'ARMATURE':
            assign_action(c, act)
    loop_action(act)
    entry.clip_cols[clip] = col
    return col


def matrix_of(m16):
    """A manifest column-major 4x4 as a mathutils Matrix."""
    return Matrix([[float(m16[c * 4 + r]) for c in range(4)] for r in range(4)])


def read_foliage(path):
    """The records of one foliage/<cell>.bin: dicts with model, layer, flags,
    placement, m (column-major 4x4, map space, absolute) and unity (t, r, s).
    Raises ValueError when the size is not a whole number of records."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) % FOLIAGE_RECORD.size:
        raise ValueError("%d bytes is not a multiple of %d" % (len(data), FOLIAGE_RECORD.size))
    out = []
    for at in range(0, len(data), FOLIAGE_RECORD.size):
        v = FOLIAGE_RECORD.unpack_from(data, at)
        a = v[4:16]
        out.append({"model": v[0], "layer": v[1], "flags": v[2], "placement": v[3],
                    "m": [a[0], a[1], a[2], 0.0, a[3], a[4], a[5], 0.0, a[6], a[7], a[8], 0.0,
                          a[9], a[10], a[11], 1.0],
                    "unity": {"t": list(v[16:19]), "r": list(v[19:23]), "s": v[23]}})
    return out


def read_foliage_colors(path, records):
    """Gives each of `records` its colour of one foliage/<cell>.colors.bin (cells[].foliage.colors): "tint",
    what its texture is multiplied by in linear, and "tint_all", whether that is on every material."""
    with open(path, "rb") as f:
        data = f.read()
    if len(data) != 4 * len(records):
        raise ValueError("%d bytes for %d records" % (len(data), len(records)))
    for k, r in enumerate(records):
        if data[k * 4 + 3] & 1:
            r["tint"] = tuple((c / 255.0 * 2.0) ** 2.2 for c in data[k * 4:k * 4 + 3])
            r["tint_all"] = bool(data[k * 4 + 3] & 2)


def vertex_colour_uses(export_dir, model, cache):
    """{material key or name: what of the mesh colour its GW2 shader draws, "colour" and/or "opacity"} from
    the model's materials.json and the export's shader facts. An effect's shader fades and tints by it; one
    that is not listed only takes weights from it. `cache`: {path: facts}, one dict per import."""
    path = os.path.join(export_dir, model.get("materials") or "")
    out = {}
    try:
        with open(path, "rb") as f:
            doc = json.loads(f.read().decode("utf-8"))
        facts_path = os.path.normpath(os.path.join(os.path.dirname(path), doc.get("shaderFactsFile") or ""))
        if facts_path not in cache:
            cache[facts_path] = {}
            with open(facts_path, "rb") as f:
                cache[facts_path] = json.loads(f.read().decode("utf-8")).get("facts") or {}
    except (OSError, ValueError):
        return out
    for e in [e for e in doc.get("materials") or [] if isinstance(e, dict)]:
        fact = cache[facts_path].get(e.get("shaderFactsRef")) or {}
        feeds = ((fact.get("inputs") or {}).get("vertexColor") or {}).get("feeds") or []
        uses = set()
        if "opacity" in feeds:
            uses = {"colour", "opacity"}
        elif any(x.get("vertexColor") for x in fact.get("emission") or []):
            uses = {"colour"}
        if uses:
            out[e.get("key") or e.get("name")] = uses
    return out


def drop_vertex_colour(mat, keep=()):
    """Takes the mesh colour out of `mat`: Blender's glTF import multiplies the base colour and the opacity
    by it, but in GW2 it holds wind and shading weights (a plant's opacity there is 0 to 0.2, so plants
    and trees did not show). `keep`: what stays, of "colour" and "opacity" (vertex_colour_uses). The colours
    stay on the mesh. True when something was taken out."""
    nt = mat.node_tree if mat.use_nodes else None
    colours = [n for n in nt.nodes if n.type == 'VERTEX_COLOR'] if nt else []
    dropped = False
    for n in colours:
        for link in [l for s in n.outputs for l in s.links]:
            if ("opacity" if link.from_socket.name == "Alpha" else "colour") in keep:
                continue
            dropped = True
            by, into = link.to_node, link.to_socket
            multiply = (by.type == 'MATH' and by.operation == 'MULTIPLY') or \
                       (by.type == 'MIX' and by.blend_type == 'MULTIPLY')
            if not multiply:   # nothing to multiply: it was the colour itself
                nt.links.remove(link)
                if into.type == 'RGBA':
                    into.default_value = (1.0, 1.0, 1.0, 1.0)
                elif into.type == 'VALUE':
                    into.default_value = 1.0
                continue
            other = [s for s in by.inputs if s.enabled and s != into and s.type == into.type and s.name != "Factor"][0]
            for out in [l for s in by.outputs for l in s.links]:
                to = out.to_socket
                if other.is_linked:
                    nt.links.new(other.links[0].from_socket, to)
                else:
                    nt.links.remove(out)
                    to.default_value = other.default_value
            nt.nodes.remove(by)
        if not any(s.is_linked for s in n.outputs):
            nt.nodes.remove(n)
            dropped = True
    return dropped


PLANT_TINT = "cm_tint"           # point attribute: the plant's colour - 1, so an object without it keeps its look
PLANT_TINT_ALL = "cm_tint_all"   # the same, only where the colour is on every material


def add_plant_tint(mat, attribute):
    """A multiply by 1 + the instancer's `attribute` before the base colour of `mat` (once)."""
    nt = mat.node_tree if mat.use_nodes else None
    if nt is None or any(n.type == 'ATTRIBUTE' and n.attribute_name in (PLANT_TINT, PLANT_TINT_ALL) for n in nt.nodes):
        return
    for bsdf in [n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED']:
        sock = bsdf.inputs["Base Color"]
        att = nt.nodes.new('ShaderNodeAttribute')
        att.attribute_type = 'INSTANCER'
        att.attribute_name = attribute
        att.label = "Plant colour"
        mul = nt.nodes.new('ShaderNodeVectorMath')
        mul.operation = 'MULTIPLY_ADD'   # colour x attribute + colour
        mul.label = "Plant colour"
        x, y = bsdf.location
        att.location, mul.location = (x - 400, y + 200), (x - 200, y + 100)
        nt.links.new(att.outputs["Vector"], mul.inputs[1])
        if sock.is_linked:
            src = sock.links[0].from_socket
            nt.links.new(src, mul.inputs[0])
            nt.links.new(src, mul.inputs[2])
        else:
            mul.inputs[0].default_value = mul.inputs[2].default_value = sock.default_value[:3]
        nt.links.new(mul.outputs[0], sock)


def euler_xyz(r):
    """Blender's XYZ Euler (R = Rz Ry Rx) of a 3x3 rotation given as rows, in
    double precision (mathutils works in float, which loses about 1e-2 near a
    90 degree Y turn; review I2)."""
    cy = math.hypot(r[0][0], r[1][0])
    if cy > 1e-9:
        return (math.atan2(r[2][1], r[2][2]), math.atan2(-r[2][0], cy), math.atan2(r[1][0], r[0][0]))
    return (math.atan2(-r[1][2], r[1][1]), math.atan2(-r[2][0], cy), 0.0)


def foliage_trs(m16, S):
    """(location, cm_rot, cm_scale) of S C_b M C_b^-1 (C_b^-1 = C_b), computed
    from the record's m in doubles: the instance's Blender matrix."""
    a = [[float(m16[c * 4 + r]) for c in range(3)] for r in range(3)]
    f = (1.0, 1.0, -1.0)
    b = [[S * f[i] * a[i][j] * f[j] for j in range(3)] for i in range(3)]
    sc = [math.sqrt(sum(b[i][j] ** 2 for i in range(3))) for j in range(3)]
    rot = [[b[i][j] / sc[j] if sc[j] > 0 else 0.0 for j in range(3)] for i in range(3)]
    loc = (S * float(m16[12]), S * float(m16[13]), -S * float(m16[14]))
    return loc, euler_xyz(rot), sc


def foliage_node_group():
    """CM_Foliage: Instance on Points of the Collection input, rotation from the
    cm_rot point attribute (Euler XYZ), scale from cm_scale; not realised."""
    ng = bpy.data.node_groups.get(FOLIAGE_GROUP)
    if ng is not None:
        return ng
    ng = bpy.data.node_groups.new(FOLIAGE_GROUP, 'GeometryNodeTree')
    ng.interface.new_socket("Geometry", in_out='INPUT', socket_type='NodeSocketGeometry')
    ng.interface.new_socket("Collection", in_out='INPUT', socket_type='NodeSocketCollection')
    ng.interface.new_socket("Geometry", in_out='OUTPUT', socket_type='NodeSocketGeometry')
    n, ln = ng.nodes, ng.links
    gi = n.new('NodeGroupInput')
    go = n.new('NodeGroupOutput')
    ci = n.new('GeometryNodeCollectionInfo')
    ci.transform_space = 'ORIGINAL'
    iop = n.new('GeometryNodeInstanceOnPoints')
    rot = n.new('GeometryNodeInputNamedAttribute')
    rot.data_type = 'FLOAT_VECTOR'
    rot.inputs["Name"].default_value = "cm_rot"
    e2r = n.new('FunctionNodeEulerToRotation')
    scl = n.new('GeometryNodeInputNamedAttribute')
    scl.data_type = 'FLOAT_VECTOR'
    scl.inputs["Name"].default_value = "cm_scale"
    ln.new(gi.outputs["Geometry"], iop.inputs["Points"])
    ln.new(gi.outputs["Collection"], ci.inputs["Collection"])
    ln.new(ci.outputs["Instances"], iop.inputs["Instance"])
    ln.new(rot.outputs["Attribute"], e2r.inputs["Euler"])
    ln.new(e2r.outputs["Rotation"], iop.inputs["Rotation"])
    ln.new(scl.outputs["Attribute"], iop.inputs["Scale"])
    ln.new(iop.outputs["Instances"], go.inputs["Geometry"])
    for k, nd in enumerate((gi, ci, rot, e2r, scl, iop, go)):
        nd.location = (k * 200.0, 0.0)
    return ng


def foliage_collection_key():
    return foliage_node_group().interface.items_tree["Collection"].identifier


def foliage_object(name, col, records, S, collection):
    """One object at identity: a vertex per record at its Blender position, the
    cm_rot and cm_scale point attributes, and the CM_Foliage modifier on the
    model's collection."""
    trs = [foliage_trs(r["m"], S) for r in records]
    me = bpy.data.meshes.new(name)
    me.from_pydata([t[0] for t in trs], [], [])
    a = me.attributes.new("cm_rot", 'FLOAT_VECTOR', 'POINT')
    a.data.foreach_set("vector", [v for t in trs for v in t[1]])
    a = me.attributes.new("cm_scale", 'FLOAT_VECTOR', 'POINT')
    a.data.foreach_set("vector", [v for t in trs for v in t[2]])
    for attribute, only_all in ((PLANT_TINT, False), (PLANT_TINT_ALL, True)):
        own = [r.get("tint") if not only_all or r.get("tint_all") else None for r in records]
        if any(own):
            a = me.attributes.new(attribute, 'FLOAT_VECTOR', 'POINT')
            a.data.foreach_set("vector", [v for t in own for v in ((t[0] - 1, t[1] - 1, t[2] - 1) if t else (0.0, 0.0, 0.0))])
    ob = bpy.data.objects.new(name, me)
    col.objects.link(ob)
    mod = ob.modifiers.new(FOLIAGE_GROUP, 'NODES')
    mod.node_group = foliage_node_group()
    mod[foliage_collection_key()] = collection
    return ob


SPEAKERS_MUTED_FROM = 32   # more prop sounds than this: the speakers start muted


def open_loading_scene():
    """Makes an empty scene the current one, for import_world to load its files in. Every import and every
    operator works through all that the current scene shows, so in the map's own scene each model took longer
    than the one before (map 191265: 0.4 s each at first, 2.3 s after 300 of 1216)."""
    own = bpy.context.scene
    loading = bpy.data.scenes.new(LOADING_SCENE)
    loading.unit_settings.scale_length = own.unit_settings.scale_length   # what the glTF importer reads of a scene
    for k in ("fps", "fps_base"):
        setattr(loading.render, k, getattr(own.render, k))
    loading.frame_start, loading.frame_current = own.frame_start, own.frame_current
    loading["own"] = own
    bpy.context.window.scene = loading


def close_loading_scene():
    """Back to the scene from before open_loading_scene; the loading scene goes, and what an import that stopped
    half way left in it."""
    loading = bpy.data.scenes[LOADING_SCENE]
    bpy.context.window.scene = loading["own"]
    bpy.data.batch_remove(list(loading.collection.all_objects))
    bpy.data.scenes.remove(loading)
    junk = bpy.data.collections.get(BONE_SHAPES)
    if junk is not None and not junk.objects:
        bpy.data.collections.remove(junk)


def closes_loading_scene(run):
    """For import_world: an error in it does not leave the user in the loading scene."""
    @functools.wraps(run)
    def guarded(*args, **kwargs):
        try:
            return run(*args, **kwargs)
        finally:
            if LOADING_SCENE in bpy.data.scenes:
                close_loading_scene()
    return guarded


def add_prop_speakers(export_dir, col, to_scene, scale, warnings):
    """One Speaker per prop sound of <export_dir>/audio/map_sounds.json, at the prop. A speaker plays
    one file, so it gets the first file of the first looping sound; sounds that only repeat now and then
    and the weather sounds (which have no place) are counted, not built. More than SPEAKERS_MUTED_FROM
    speakers start muted. An export without the file gives none. Returns (speakers, muted, skipped, more):
    skipped = prop sounds with no speaker, more = further looping sounds of props that have one."""
    path = os.path.join(export_dir, "audio", "map_sounds.json")
    if not os.path.isfile(path):
        return 0, False, 0, 0
    try:
        with open(path, "rb") as f:
            doc = json.loads(f.read().decode("utf-8"))
    except (OSError, ValueError) as e:
        warnings.append("sounds: audio/map_sounds.json did not read: %s" % e)
        return 0, False, 0, 0
    scripts = doc.get("scripts") or {}
    emitters = doc.get("emitters") or []
    per_metre = 1.0 / 0.0254   # map units per metre, unless the file shows another
    for e in emitters:
        u, m = Vector(e.get("unity") or (0, 0, 0)), Vector(e.get("map") or (0, 0, 0))
        if u.length > 1e-6 and m.length > 1e-6:
            per_metre = m.length / u.length
            break
    todo = []
    skipped = more = 0
    for e in emitters:
        sc = scripts.get(str(e.get("script"))) or {}
        by_index = {x.get("index"): x for x in sc.get("sounds") or []}
        pick = None
        for i in e.get("play") or []:
            x = by_index.get(i)
            if x and x.get("mode") == "loop" and any(f.get("path") for f in x.get("files") or []):
                if pick is None:
                    pick = x
                else:
                    more += 1
        if pick is None:
            skipped += 1
            continue
        todo.append((e, pick))
    muted = len(todo) > SPEAKERS_MUTED_FROM
    sounds = {}
    made = 0
    for e, x in todo:
        rel = next(f["path"] for f in x["files"] if f.get("path"))
        if rel not in sounds:
            try:
                sounds[rel] = bpy.data.sounds.load(os.path.join(export_dir, rel), check_existing=True)
            except RuntimeError as err:
                sounds[rel] = None
                warnings.append("sounds: %s did not load: %s" % (rel, err))
        if sounds[rel] is None:
            skipped += 1
            continue
        # speaker_add (not bpy.data.speakers.new): it also makes the NLA sound strip a speaker needs to play
        bpy.ops.object.speaker_add()
        ob = bpy.context.active_object
        ob.name = "Sound %s %s" % (e.get("script"), e.get("prop"))
        move_to(ob, col)
        ob.location = to_scene @ Vector([float(v) for v in e.get("map") or (0, 0, 0)])
        sp = ob.data
        sp.sound = sounds[rel]
        vol = x.get("volume") or [1.0, 1.0]
        sp.volume = max(0.0, min(1.0, float(vol[-1]) * float((scripts.get(str(e.get("script"))) or {}).get("volume", 1.0))))
        rng = x.get("range") or {"min": 3.0, "max": 25.0}
        sp.distance_reference = max(0.01, float(rng.get("min", 3.0))) * per_metre * scale
        sp.distance_max = max(sp.distance_reference, float(rng.get("max", 25.0)) * per_metre * scale)
        sp.muted = muted
        ob["castlemist_sound_script"] = int(e.get("script") or 0)
        ob["castlemist_prop"] = int(e.get("prop") or 0)
        made += 1
    return made, muted and made > 0, skipped, more


LIGHTS_HIDDEN_FROM = 128   # more lights than this: they start hidden (Blender slows down)


def add_map_lights(man, col, to_scene, scale, night=False):
    """One Point or Spot light per light the map places (mapLights), in its day or night state. The game's light
    falls evenly from `near` to nothing at `far`; Blender's falls with the square of the distance, so the power is
    set to give the same light half way out, and the light is cut off at `far`. Returns (lights, hidden). An
    export without `strength` (made before 0.6.3) gives none."""
    todo = [l for l in (man.get("mapLights") or {}).get("lights") or []
            if l.get("state") == int(night) and (l.get("strength") or 0) > 0 and (l.get("far") or 0) > 0 and l.get("map")]
    for i, l in enumerate(todo):
        spot = bool(l.get("spot")) and bool(l.get("mapDirection"))
        d = bpy.data.lights.new("Map light %d" % i, 'SPOT' if spot else 'POINT')
        d.color = [float(v) for v in l["color"]]
        far = float(l["far"]) * scale
        d.energy = 0.5 * math.pi ** 2 * float(l["strength"]) * far * far
        d.use_custom_distance = True
        d.cutoff_distance = far
        ob = bpy.data.objects.new(d.name, d)
        col.objects.link(ob)
        ob.location = to_scene @ Vector([float(v) for v in l["map"]])
        if spot:
            outer, inner = float(l.get("outerAngle") or 0.8), float(l.get("innerAngle") or 0.0)
            d.spot_size = max(0.02, min(math.pi, 2.0 * outer))
            d.spot_blend = max(0.0, min(1.0, 1.0 - inner / max(outer, 0.01)))
            way = (to_scene.to_3x3() @ Vector([float(v) for v in l["mapDirection"]])).normalized()
            ob.rotation_mode = 'QUATERNION'
            ob.rotation_quaternion = way.to_track_quat('-Z', 'Y')
        ob["castlemist_strength"] = float(l["strength"])
        ob["castlemist_near"] = float(l.get("near") or 0.0)
        ob["castlemist_far"] = float(l["far"])
    hidden = len(todo) > LIGHTS_HIDDEN_FROM
    if hidden:
        col.hide_viewport = col.hide_render = True
    return len(todo), hidden


def import_world(export_dir, colliders=True, dark_decal=True, scale=1.0, verify=False, foliage_mode="all",
                 foliage_density=1.0, sounds=True, lights="day"):
    """Builds the scene from <export_dir>/manifest.json (spec D6 "Blender"):
      GW2 <fileId>
        Models (excluded from the view layer): <fileId> per model from its .glb,
               baked (bake_objects), and <fileId>_<clip> per clip placed; a model's
               "<node>_LOD<k>" meshes (Task 15b) go to "<fileId> LOD<k>", hidden
               and never instanced, so the scene shows LOD0
        Cells/<id>: <id> Terrain, <id> Water, <id> Props (collection-instance
               empties, matrix_world = S C_b M C_b^-1, C_b = diag(1, 1, -1),
               S = scale), <id> Colliders (hidden) and <id> Foliage: one
               geometry-nodes object "<id> <fileId> foliage" per model with
               records in the cell's foliage bin (world-foliage D8), a point
               per record, instanced by the shared CM_Foliage group
        A missing or malformed foliage bin is an IMPORT_ERROR naming it (the
        import returns False); records of a failed or missing model are skipped
        and counted.
        Frame Probe (probe.glb at frameProbe.map), Spawn, Sun
        Sounds: a Speaker per prop sound (add_prop_speakers; off with sounds=False)
        Lights: the lights the map places (add_map_lights; lights="day", "night" or "off")
      World: sky.equirect as an Environment Texture, else the ambient colour.
    Materials (Task 15d): one per material key (glTF extras castlemistMaterialKey) and per
    dark-decal / uvScroll variant, shared by every model and LOD level that uses it and named
    by the manifest's sharedMaterials table; an export without keys keeps one per model.
    A placement's texture swaps (instances[].blit) give it a copy of the model's collection, one per
    set of swaps, with the meshes shared and one material copy per (material, swaps); its colour
    (instances[].color) the same way. A model's far stand-ins (lods.farMeshes) and the parts its clip
    hides (hiddenParts) are not shown. instances[].constants are not used: these materials have no such inputs.
    Dark-decal materials get blend_method 'BLEND' (unless dark_decal is off);
    uvScroll entries get a Mapping-node driver frame / fps * scroll. Returns
    True, or with verify the verification's result."""
    t0 = time.time()
    export_dir = os.path.abspath(export_dir)   # Blender reads a relative image path from the .blend's folder
    with open(os.path.join(export_dir, "manifest.json"), "rb") as f:
        man = json.loads(f.read().decode("utf-8"))
    if bpy.app.background:
        empty_scene()
    scene = bpy.context.scene
    S = Matrix.Scale(float(scale), 4)
    warnings = []
    file_id = (man.get("map") or {}).get("fileId", 0)
    root = new_collection("GW2 %s" % file_id, scene.collection)
    models_col = new_collection("Models", root)
    cells_col = new_collection("Cells", root)
    open_loading_scene()

    # Models, baked once each. Task 15d: one Blender material per material key (and variant), shared
    # by every model and LOD level that uses it.
    entries = {}
    n_decal = n_scroll = n_lod = n_replaced = n_stand_ins = n_layered = 0
    tint_names = {f.get("model"): set(f.get("tintMaterials") or [])
                  for f in ((man.get("foliage") or {}).get("models") or [])}
    tint_keys = set()   # keys of the materials a plant's colour is on
    shared_mats = {}
    shader_facts = {}   # vertex_colour_uses' cache
    key_names = {e.get("key"): e.get("name") for e in ((man.get("sharedMaterials") or {}).get("entries") or [])
                 if isinstance(e, dict)}
    for k, m in enumerate(man.get("models") or []):
        if m.get("status") != "ok" or not m.get("glb"):
            continue
        path = os.path.join(export_dir, m["glb"])
        if not os.path.isfile(path):
            warnings.append("model %s: %s missing" % (m.get("fileId"), m["glb"]))
            continue
        names, acts = import_glb(path)
        arms = bake_objects(alive(names), acts)
        objs = alive(names)
        col = new_collection(str(m.get("fileId")), models_col)
        lod_cols = {}
        for o in objs:
            lv = lod_level(o.name) if o.type == 'MESH' else 0
            if lv:
                # Task 15b: LOD1/LOD2 meshes, one collection per level beside the model's, never
                # instanced and hidden for render: the scene shows LOD0, as before.
                if lv not in lod_cols:
                    lod_cols[lv] = new_collection("%s LOD%d" % (m.get("fileId"), lv), models_col)
                    lod_cols[lv].hide_render = True
                    lod_cols[lv].hide_viewport = True
                move_to(o, lod_cols[lv])
                n_lod += 1
            else:
                move_to(o, col)
        for a in acts:
            a.use_fake_user = True
        for a in arms:   # the base collection stands at rest; clip copies play
            if a.animation_data:
                a.animation_data.action = None
                for t in list(a.animation_data.nla_tracks):
                    a.animation_data.nla_tracks.remove(t)
        entries[k] = ModelEntry(k, m.get("fileId"), col, {base_name(a.name): a for a in acts})
        entries[k].lod_cols = lod_cols
        entries[k].swappable = read_swappable(export_dir, m)
        # Every part is in the model's collection. Its far stand-ins lie over the real meshes and show
        # only far away in the game: hidden, unless the model has nothing else. So are the parts the
        # clip (here: none) never shows.
        lods = m.get("lods") or {}
        stand_ins = set(lods.get("hiddenMeshes") or [])
        far = set(lods.get("farMeshes") or [])
        if any(o.type == 'MESH' and base_name(o.name) not in far | stand_ins for o in col.objects):
            stand_ins |= far
        n_stand_ins += hide_stand_ins(col, stand_ins, models_col)
        entries[k].hidden = m.get("hiddenParts") or {}
        show_parts(col.objects, entries[k].hidden.get("") or ())
        entries[k].lod_levels = int((m.get("lods") or {}).get("levels") or 1)
        dark_names = set(m.get("darkDecalMaterials") or []) if dark_decal else set()
        scrolls = {}
        for sc in m.get("uvScroll") or []:
            if isinstance(sc, dict) and sc.get("material") not in scrolls and len(sc.get("scroll") or ()) == 2:
                scrolls[sc.get("material")] = sc
        colour_uses = vertex_colour_uses(export_dir, m, shader_facts)
        for mat in materials_of(objs):   # before they are shared and renamed
            drop_vertex_colour(mat, colour_uses.get(mat.get(MATERIAL_KEY) or base_name(mat.name), ()))
            if base_name(mat.name) in tint_names.get(k, ()):
                mat[PLANT_TINT] = True
                tint_keys.add(mat.get(MATERIAL_KEY) or None)
        tint_keys.discard(None)
        # Only this model's new materials get the switches below; a shared one already has them.
        mats, replaced = share_materials(objs, shared_mats, dark_names, scrolls, key_names)
        n_replaced += replaced
        if dark_decal:
            names = dark_names
            for mat in mats:
                if base_name(mat.name) in names:
                    make_dark_decal(mat)
                    n_decal += 1
        takes = set(m.get("colorMaterials") or [])
        for mat in mats:
            if base_name(mat.name) in takes:
                mat[TAKES_COLOR] = True
        for sc in m.get("uvScroll") or []:
            uv_index = int(sc.get("uvIndex", 0))
            for mat in mats:
                if base_name(mat.name) != sc.get("material"):
                    continue
                users = [o for o in objs if o.type == 'MESH' and mat.name in [x.name for x in o.data.materials if x]]
                layers = users[0].data.uv_layers if users else []
                uv_name = layers[uv_index].name if uv_index < len(layers) else ""
                n_scroll += add_uv_scroll(mat, uv_index, sc.get("scroll", [0, 0]), uv_name, scene)
        layered = {e.get("key"): e for e in m.get("colorLayers") or [] if isinstance(e, dict)}
        for mat in mats:   # last: the textures above are the first layer's
            e = layered.get(mat.get(MATERIAL_KEY))
            if e is None:
                continue
            users = [o for o in objs if o.type == 'MESH' and mat.name in [x.name for x in o.data.materials if x]]
            uv_names = [u.name for u in users[0].data.uv_layers] if users else []
            if add_color_layers(mat, e["layers"], uv_names, export_dir):
                n_layered += 1
                if any(l.get("placementColor") for l in e["layers"]):
                    mat[TAKES_COLOR] = True
            else:
                warnings.append("model %s: %s keeps only its first colour texture" % (m.get("fileId"), mat.name))
        name_shared(mats, key_names)

    # Cells.
    cell_info = []
    placed = {}
    swap_mats = {}          # (material, swaps) -> its copy
    tint_mats = {}          # (material, colour) -> its copy
    swap_missing = set()
    n_swapped = n_tinted = 0
    skipped = 0
    errors = []
    foliage = []          # (object, records, cell)
    vm = _validator()
    ltype = [l.get("type") if isinstance(l, dict) else None
             for l in ((man.get("foliage") or {}).get("layers") or [])]
    fol_skipped = 0
    for cell in man.get("cells") or []:
        cid = cell["id"]
        ccol = new_collection(cid, cells_col)
        props = new_collection(cid + " Props", ccol)
        ccoll = new_collection(cid + " Colliders", ccol)
        ci = {"id": cid, "terrain": None, "water": None, "colliders": [], "wantTerrain": cell.get("chunks") is not None and cell.get("terrain", True),
              "wantWater": cell.get("water") is not None}
        if cell.get("glb") and os.path.isfile(os.path.join(export_dir, cell["glb"])):
            names, _acts = import_glb(os.path.join(export_dir, cell["glb"]))
            bake_objects(alive(names), [])
            for o in alive(names):
                b = base_name(o.name)
                if b.startswith("Collider_"):
                    if not colliders:
                        bpy.data.objects.remove(o)
                        continue
                    move_to(o, ccoll)
                    ci["colliders"].append(o)
                else:
                    move_to(o, ccol)
                    if b == "Terrain":
                        ci["terrain"] = o
                    elif b == "Water":
                        ci["water"] = o
                o.name = "%s %s" % (cid, b)
                o.matrix_world = S @ o.matrix_world
        elif cell.get("glb"):
            warnings.append("cell %s: %s missing" % (cid, cell["glb"]))
        ccoll.hide_viewport = True
        ccoll.hide_render = True
        for inst in cell.get("instances") or []:
            entry = entries.get(inst.get("model"))
            if entry is None:
                skipped += 1
                continue
            col = clip_collection(entry, inst["clip"], models_col, warnings) if inst.get("clip") else entry.col
            if inst.get("blit"):
                own = swap_collection(entry, col, inst["blit"], models_col, swap_mats, export_dir, swap_missing)
                n_swapped += own is not col
                col = own
            if inst.get("color"):
                own = tint_collection(entry, col, inst["color"], models_col, tint_mats)
                n_tinted += own is not col
                col = own
            e = bpy.data.objects.new("%s p%d" % (entry.file_id, inst.get("prop", 0)), None)
            e.instance_type = 'COLLECTION'
            e.instance_collection = col
            e.empty_display_size = 1.0
            props.objects.link(e)
            # Quaternion, not the default XYZ Euler: matrix_world is decomposed into the
            # rotation mode, and XYZ loses up to 1e-2 relative near a 90 degree Y turn
            # (gimbal lock; review I2), QUATERNION about 1e-6.
            e.rotation_mode = 'QUATERNION'
            e.matrix_world = S @ C_B @ matrix_of(inst["m"]) @ C_B
            e["castlemist_cell"] = cid
            e["castlemist_prop"] = int(inst.get("prop", 0))
            placed[(cid, int(inst.get("prop", 0)))] = (e, inst, cell)
        fol = cell.get("foliage")
        if isinstance(fol, dict) and fol.get("file"):
            path = os.path.join(export_dir, fol["file"])
            recs = None
            if not os.path.isfile(path):
                errors.append("foliage: cell %s: missing file %s" % (cid, fol["file"]))
            else:
                try:
                    recs = read_foliage(path)
                except (OSError, ValueError) as ex:
                    errors.append("foliage: cell %s: %s: %s" % (cid, fol["file"], ex))
                try:
                    if recs and fol.get("colors"):
                        read_foliage_colors(os.path.join(export_dir, fol["colors"]), recs)
                except (OSError, ValueError) as ex:
                    errors.append("foliage: cell %s: %s: %s" % (cid, fol["colors"], ex))
                if recs is not None and len(recs) != fol.get("records"):
                    errors.append("foliage: cell %s: %s holds %d records, the manifest says %s"
                                  % (cid, fol["file"], len(recs), fol.get("records")))
            by_model = {}
            for r in recs or []:
                if r["model"] not in entries:
                    fol_skipped += 1
                    continue
                li = r["layer"]
                t = ltype[li] if li < len(ltype) else None
                kind = "tree" if li == vm.FOLIAGE_GEOMETRY_ONLY_LAYER or t == 3 else ("small" if t in (1, 2) else None)
                if vm.foliage_shown(foliage_mode, kind, r["flags"]) and                         vm.foliage_keep(r["placement"], r["flags"], foliage_density):
                    by_model.setdefault(r["model"], []).append(r)
            if by_model:
                fcol = new_collection(cid + " Foliage", ccol)
                for mi in sorted(by_model):
                    entry = entries[mi]
                    ob = foliage_object("%s %s foliage" % (cid, entry.file_id), fcol, by_model[mi],
                                        float(scale), entry.col)
                    ob["castlemist_cell"] = cid
                    ob["castlemist_foliage_model"] = mi
                    if any(r.get("tint") for r in by_model[mi]):
                        every = any(r.get("tint_all") for r in by_model[mi])
                        for mat in materials_of(entry.col.objects):
                            if mat.get(PLANT_TINT) or mat.get(MATERIAL_KEY) in tint_keys:
                                add_plant_tint(mat, PLANT_TINT)
                            elif every:
                                add_plant_tint(mat, PLANT_TINT_ALL)
                    foliage.append((ob, by_model[mi], cell))
        cell_info.append(ci)
    close_loading_scene()
    if swap_missing:
        warnings.append("texture swaps: %d files are not in the export; those props keep the model's own" % len(swap_missing))
    if fol_skipped:
        warnings.append("foliage: %d records of failed or missing models skipped" % fol_skipped)
    for ci in cell_info:
        lcc = layer_collection(bpy.data.collections[ci["id"] + " Colliders"])
        if lcc is not None:
            lcc.hide_viewport = True
    lcm = layer_collection(models_col)
    if lcm is not None:
        lcm.exclude = True

    # Frame probe, spawn, sun, world.
    probe = man.get("frameProbe")
    probe_result = (False, "PROBE FAIL no frameProbe in the manifest", None)
    if probe and probe.get("glb") and os.path.isfile(os.path.join(export_dir, probe["glb"])):
        names, _acts = import_glb(os.path.join(export_dir, probe["glb"]))
        bake_objects(alive(names), [])
        objs = alive(names)
        pcol = new_collection("Frame Probe", root)
        at = S @ C_B @ Vector([float(v) for v in probe.get("map") or (0, 0, 0)])
        for o in objs:
            move_to(o, pcol)
            o.matrix_world = Matrix.Translation(at) @ S @ o.matrix_world
        bpy.context.view_layer.update()
        probe_result = measure_probe(objs, at)
        # Measured: hidden from then on, so a render or view from the spawn is not
        # blocked by the probe (review M6; the Unity importer hides it too).
        for o in objs:
            o.hide_render = True
        pcol.hide_render = True
        lpc = layer_collection(pcol)
        if lpc is not None:
            lpc.hide_viewport = True
    spawn = man.get("spawn")
    if spawn and spawn.get("map"):
        sp = bpy.data.objects.new("Spawn", None)
        sp.empty_display_type = 'SINGLE_ARROW'
        root.objects.link(sp)
        sp.location = S @ C_B @ Vector([float(v) for v in spawn["map"]])
    light = man.get("light")
    sun = (light or {}).get("sun")
    if sun and sun.get("blenderDirection"):
        ld = bpy.data.lights.new("Sun", 'SUN')
        ld.color = [float(c) for c in sun.get("color", (1, 1, 1))][:3]
        ld.energy = float(sun.get("intensity", 1.0))
        so = bpy.data.objects.new("Sun", ld)
        root.objects.link(so)
        d = Vector([float(c) for c in sun["blenderDirection"]]).normalized()
        so.rotation_mode = 'QUATERNION'
        so.rotation_quaternion = d.to_track_quat('-Z', 'Y')   # a Sun lamp shines along its -Z
        if spawn and spawn.get("map"):
            so.location = S @ C_B @ Vector([float(v) for v in spawn["map"]])
    world = bpy.data.worlds.new("GW2 %s" % file_id)
    scene.world = world
    world.use_nodes = True
    bg = next(n for n in world.node_tree.nodes if n.type == 'BACKGROUND')
    sky = man.get("sky")
    equirect = sky.get("equirect") if sky else None
    if equirect and os.path.isfile(os.path.join(export_dir, equirect)):
        env = world.node_tree.nodes.new('ShaderNodeTexEnvironment')
        env.image = bpy.data.images.load(os.path.join(export_dir, equirect), check_existing=True)
        world.node_tree.links.new(env.outputs["Color"], bg.inputs["Color"])
    else:
        if equirect:
            warnings.append("sky: %s missing" % equirect)
        amb = (light or {}).get("ambient") or (0.05, 0.05, 0.05)
        bg.inputs["Color"].default_value = [float(c) for c in amb][:3] + [1.0]

    n_speakers = n_sound_skipped = n_sound_more = 0
    speakers_muted = False
    if sounds:
        sounds_col = new_collection("Sounds", root)
        open_loading_scene()   # each speaker is an operator call
        n_speakers, speakers_muted, n_sound_skipped, n_sound_more = add_prop_speakers(
            export_dir, sounds_col, S @ C_B, float(scale), warnings)
        close_loading_scene()
        if n_speakers:   # the last one is selected, as a new speaker always is
            for o in [o for o in scene.objects if o.select_get() and o != sounds_col.objects[-1]]:
                o.select_set(False)
        if speakers_muted:
            warnings.append("sounds: %d speakers start muted (more than %d); unmute the ones you want" % (
                n_speakers, SPEAKERS_MUTED_FROM))
        if n_sound_skipped:
            warnings.append("sounds: %d prop sounds have no speaker (they repeat now and then, or the file did "
                            "not load)" % n_sound_skipped)
        if n_sound_more:
            warnings.append("sounds: %d more looping sounds were left out: a speaker plays only the first one of its "
                            "prop" % n_sound_more)
    print("IMPORT_SOUNDS speakers=%d muted=%d skipped=%d more=%d" % (n_speakers, int(speakers_muted), n_sound_skipped, n_sound_more))

    if lights != "off":
        n_lights, lights_hidden = add_map_lights(man, new_collection("Lights", root), S @ C_B, float(scale), lights == "night")
        if lights_hidden:
            warnings.append("lights: the %d lights start hidden (more than %d slow Blender down); show the Lights "
                            "collection to use them" % (n_lights, LIGHTS_HIDDEN_FROM))
        print("IMPORT_LIGHTS lights=%d hidden=%d" % (n_lights, int(lights_hidden)))

    bpy.context.view_layer.update()
    for w in warnings:
        print("IMPORT_WARN " + w)
    for e in errors:
        print("IMPORT_ERROR " + e)
    print("IMPORT models=%d cells=%d instances=%d skipped=%d foliageObjects=%d foliageRecords=%d "
          "foliageSkipped=%d darkDecal=%d uvScroll=%d lodObjects=%d sharedMaterials=%d materialsReplaced=%d "
          "swappedProps=%d swapMaterials=%d tintedProps=%d tintMaterials=%d standIns=%d "
          "seconds=%.1f" % (
              len(entries), len(cell_info), len(placed), skipped, len(foliage), sum(len(f[1]) for f in foliage),
              fol_skipped, n_decal, n_scroll, n_lod, len(shared_mats), n_replaced, n_swapped, len(swap_mats),
              n_tinted, len(tint_mats), n_stand_ins,
              time.time() - t0))
    if not verify:
        return not errors
    return verify_world(man, placed, cell_info, probe_result, colliders, S, foliage, errors, entries)


import_world = closes_loading_scene(import_world)


def verify_foliage(foliage, S, fails):
    """world-foliage D8 --verify: each foliage object's evaluated instances
    (depsgraph.object_instances, through one reference mesh of the model's
    collection) against the records' Unity TRS under the cell origin, as the
    props are checked: 3x3 within 1e-4, translation within 1e-4 max(1, |t|).
    Each record must be matched by exactly one instance."""
    print("FOLIAGE_OBJECTS %d" % len(foliage))
    print("FOLIAGE_KEPT %d" % sum(len(f[1]) for f in foliage))
    by_ob = {}
    for ob, recs, cell in foliage:
        col = ob.modifiers[FOLIAGE_GROUP][foliage_collection_key()]
        meshes = sorted((o for o in col.all_objects if o.type == 'MESH'), key=lambda o: o.name)
        if not meshes:
            fails.append("foliage %s: model collection %s has no mesh" % (ob.name, col.name))
            continue
        by_ob[ob.name] = (meshes[0], recs, cell, [])
    dg = bpy.context.evaluated_depsgraph_get()
    for inst in dg.object_instances:
        if not inst.is_instance or inst.parent is None:
            continue
        slot = by_ob.get(inst.parent.original.name)
        if slot is not None and inst.object.original == slot[0]:
            slot[3].append(inst.matrix_world.copy() @ slot[0].matrix_world.inverted())
    n_inst = sum(len(v[3]) for v in by_ob.values())
    print("FOLIAGE_INSTANCES %d" % n_inst)
    want = sum(len(f[1]) for f in foliage)
    if n_inst != want:
        fails.append("foliage instances %d != records %d" % (n_inst, want))
    err_r = err_t = 0.0
    for name, (_ref, recs, cell, got) in by_ob.items():
        origin = C_B @ Vector([float(v) for v in cell["origin"]])
        exp = []
        kd = KDTree(len(recs))
        for k, r in enumerate(recs):
            t, q, s = r["unity"]["t"], r["unity"]["r"], float(r["unity"]["s"])
            U = Matrix.Translation(Vector(t)) @ Quaternion((q[3], q[0], q[1], q[2])).to_matrix().to_4x4() @ Matrix.Scale(s, 4)
            B = Matrix.Scale(S, 4) @ Matrix.Translation(origin) @ P_UB @ U @ P_UB
            exp.append(B)
            kd.insert(B.translation, k)
        kd.balance()
        hit = [0] * len(recs)
        for M in got:
            # Two layers can put a plant on one spot: of those there, the one turned like this.
            near = kd.find_n(M.translation, 4)
            k = min((n for n in near if n[2] <= near[0][2] + 1e-3),
                    key=lambda n: sum(abs(M[i][j] - exp[n[1]][i][j]) for i in range(3) for j in range(3)))[1]
            hit[k] += 1
            B = exp[k]
            for i in range(3):
                for j in range(3):
                    err_r = max(err_r, abs(M[i][j] - B[i][j]))
                err_t = max(err_t, abs(M[i][3] - B[i][3]) / max(1.0, B.translation.length))
        if any(h != 1 for h in hit):
            fails.append("foliage %s: %d records not matched by exactly one instance"
                         % (name, sum(1 for h in hit if h != 1)))
    print("FOLIAGE_MATRIX_MAX_ERR %.3g" % max(err_r, err_t))
    if not (err_r < 1e-4 and err_t < 1e-4):
        fails.append("foliage matrix error rot=%.3g t=%.3g" % (err_r, err_t))


def verify_lods(entries, fails):
    """Task 15b: every model with lods.levels > 1 has its LOD meshes in hidden per-level collections, none of
    them in a collection that is instanced (the model's own or a clip copy), and no level >= levels."""
    models = objects = shared = 0
    hidden = materials_ok = True
    for e in (entries or {}).values():
        n = sum(len(c.objects) for c in e.lod_cols.values())
        if e.lod_levels > 1:
            models += 1
            if n == 0:
                fails.append("model %s: lods.levels %d but no LOD meshes" % (e.file_id, e.lod_levels))
        objects += n
        for k, c in e.lod_cols.items():
            if k >= e.lod_levels:
                fails.append("model %s: LOD%d mesh beyond lods.levels %d" % (e.file_id, k, e.lod_levels))
            hidden = hidden and c.hide_render
        lod0 = {base_name(o.name): o for o in e.col.objects if o.type == 'MESH'}
        for c in e.lod_cols.values():
            for o in c.objects:
                z = lod0.get(_LOD_SUFFIX.sub("", base_name(o.name)))
                # The LOD0 object's material datablocks, never a copy per level.
                if z is not None and [m.name if m else None for m in o.data.materials] !=                         [m.name if m else None for m in z.data.materials]:
                    fails.append("model %s: %s materials differ from %s" % (e.file_id, o.name, z.name))
                    materials_ok = False
                elif z is not None:
                    shared += 1
        for c in [e.col] + list(e.clip_cols.values()):
            if any(lod_level(o.name) for o in c.objects if o.type == 'MESH'):
                fails.append("model %s: a LOD mesh in an instanced collection" % e.file_id)
    print("LODS models=%d objects=%d hidden=%d sameMaterials=%d/%d" % (models, objects, 1 if hidden else 0, shared, objects))
    if not hidden:
        fails.append("LOD collections render")


def verify_materials(entries, fails):
    """Task 15d: one Blender material per variant (MATERIAL_VARIANT unique), and every keyed material
    any model object (LOD levels and clip copies included) draws is that kept one."""
    seen, keys = {}, set()
    for mat in bpy.data.materials:
        v = mat.get(MATERIAL_VARIANT)
        if isinstance(v, str):
            if v in seen:
                fails.append("materials %s and %s are both %s" % (seen[v], mat.name, v))
            seen[v] = mat.name
            keys.add(mat.get(MATERIAL_KEY))
    slots = 0
    for e in (entries or {}).values():
        for c in [e.col] + list(e.lod_cols.values()) + list(e.clip_cols.values()):
            for o in c.objects:
                if o.type != 'MESH':
                    continue
                for m in o.data.materials:
                    if m is None or not isinstance(m.get(MATERIAL_KEY), str):
                        continue
                    slots += 1
                    if not isinstance(m.get(MATERIAL_VARIANT), str):
                        fails.append("model %s: %s draws %s, not its shared material" % (e.file_id, o.name, m.name))
    print("MATERIALS keys=%d materials=%d slots=%d" % (len(keys), len(seen), slots))


def verify_world(man, placed, cell_info, probe_result, colliders, S, foliage=(), errors=(), entries=None):
    """The headless checks of spec "Testing" (Blender). The instance matrices are
    checked against the manifest's other form of each placement, its Unity TRS
    under the cell origin (t, r, s; map_to_unity frame): S T(C_b origin) P U P,
    P the Unity -> Blender axis swap -- not against the matrix the importer used."""
    fails = []
    want = sum(len(c.get("instances") or []) for c in man.get("cells") or [])
    empties = [o for o in bpy.data.objects if o.instance_type == 'COLLECTION' and o.instance_collection is not None
               and "castlemist_prop" in o]
    print("INSTANCES %d" % len(empties))
    if len(empties) != want:
        fails.append("instances %d != manifest %d" % (len(empties), want))
    err = 0.0
    for (_cid, _prop), (e, inst, cell) in placed.items():
        u = inst.get("unity")
        if not u:
            fails.append("instance without unity TRS")
            continue
        t, r, s = u["t"], u["r"], float(u["s"])
        U = Matrix.Translation(Vector(t)) @ Quaternion((r[3], r[0], r[1], r[2])).to_matrix().to_4x4() @ Matrix.Scale(s, 4)
        origin = C_B @ Vector([float(v) for v in cell["origin"]])
        B = S @ Matrix.Translation(origin) @ P_UB @ U @ P_UB
        M = e.matrix_world
        for i in range(4):
            for j in range(4):
                err = max(err, abs(M[i][j] - B[i][j]) / max(1.0, abs(B[i][j])))
    print("MATRIX_MAX_ERR %.3g" % err)
    if not err < 1e-4:
        fails.append("matrix error %.3g" % err)
    ok, line, ext = probe_result
    print(line)
    if ext:
        print(ext)
    if not ok:
        fails.append("probe")
    want_t = sum(1 for c in cell_info if c["wantTerrain"])
    n_t = sum(1 for c in cell_info if c["terrain"] is not None and
              any(image_ok(n.image) for m in materials_of([c["terrain"]]) for n in image_nodes_of(m)))
    print("TERRAIN_IMAGES %d" % n_t)
    if n_t != want_t:
        fails.append("terrain images %d of %d" % (n_t, want_t))
    want_w = sum(1 for c in cell_info if c["wantWater"])
    n_w = sum(1 for c in cell_info if c["water"] is not None and
              any(image_ok(n.image) for m in materials_of([c["water"]]) for n in image_nodes_of(m)))
    print("WATER_IMAGES %d" % n_w)
    if n_w != want_w:
        fails.append("water images %d of %d" % (n_w, want_w))
    cols = [o for c in cell_info for o in c["colliders"]]
    hidden = all(not o.visible_get() and o.users_collection[0].hide_render for o in cols)
    print("COLLIDERS %d" % len(cols))
    print("COLLIDERS_HIDDEN %d" % (1 if hidden else 0))
    if not hidden:
        fails.append("colliders visible")
    want_c = sum(int(c.get("colliderParts") or 0) for c in man.get("cells") or []) if colliders else 0
    if len(cols) != want_c:
        fails.append("colliders %d != %d" % (len(cols), want_c))
    verify_foliage(foliage, S[0][0], fails)
    verify_lods(entries, fails)
    verify_materials(entries, fails)
    fails.extend(errors)
    print("VERIFY OK" if not fails else "VERIFY FAIL " + "; ".join(fails))
    return not fails


def main():
    if bpy.app.version < (4, 1, 0):   # Mesh.corner_normals and the glTF importer's behaviour (review M4)
        print("castlemist_world.py needs Blender 4.1 or newer; this is %s" % bpy.app.version_string)
        sys.exit(2)
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if not args:
        raise SystemExit(__doc__)
    ok = True
    i = 0
    n_files, n_done = args.count("--to-fbx-file"), 0
    while i < len(args):
        cmd = args[i]
        if cmd in ("--to-fbx", "--to-fbx-file", "--check-probe", "--check-skinned-probe", "--import") and i + 1 >= len(args):
            raise SystemExit(cmd + " needs a path")
        if cmd == "--to-fbx":
            ok = to_fbx(args[i + 1]) and ok
            i += 2
        elif cmd == "--to-fbx-file":
            ok = to_fbx_file(args[i + 1]) and ok
            n_done += 1
            show_count(n_done, n_files)
            i += 2
        elif cmd == "--check-probe":
            ok = check_probe(args[i + 1]) and ok
            i += 2
        elif cmd == "--check-skinned-probe":
            ok = check_skinned_probe(args[i + 1]) and ok
            i += 2
        elif cmd == "--import":
            opts = {"colliders": True, "dark_decal": True, "scale": 1.0, "verify": False,
                    "foliage_mode": "all", "foliage_density": 1.0, "sounds": True, "lights": "day"}
            save = None
            export_dir = args[i + 1]
            i += 2
            while i < len(args) and args[i] in ("--no-colliders", "--no-dark-decal", "--no-sounds", "--scale", "--verify", "--save",
                                         "--foliage", "--foliage-density", "--lights"):
                a = args[i]
                if a == "--no-colliders":
                    opts["colliders"] = False
                elif a == "--no-dark-decal":
                    opts["dark_decal"] = False
                elif a == "--no-sounds":
                    opts["sounds"] = False
                elif a == "--verify":
                    opts["verify"] = True
                elif a in ("--scale", "--save", "--foliage", "--foliage-density", "--lights"):
                    if i + 1 >= len(args):
                        raise SystemExit(a + " needs a value")
                    if a == "--scale":
                        opts["scale"] = float(args[i + 1])
                        if not opts["scale"] > 0 or not math.isfinite(opts["scale"]):
                            raise SystemExit("--scale must be positive")
                    elif a == "--foliage":
                        if args[i + 1] not in FOLIAGE_MODES:
                            raise SystemExit("--foliage must be one of " + "|".join(FOLIAGE_MODES))
                        opts["foliage_mode"] = args[i + 1]
                    elif a == "--lights":
                        if args[i + 1] not in ("day", "night", "off"):
                            raise SystemExit("--lights must be day, night or off")
                        opts["lights"] = args[i + 1]
                    elif a == "--foliage-density":
                        opts["foliage_density"] = float(args[i + 1])
                        if not 0.0 <= opts["foliage_density"] <= 1.0:
                            raise SystemExit("--foliage-density must be in 0..1")
                    else:
                        save = args[i + 1]
                    i += 1
                i += 1
            ok = import_world(export_dir, **opts) and ok
            if save:
                bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(save))
        else:
            raise SystemExit("unknown argument " + cmd)
    if not ok:
        sys.exit(1)


if __name__ == "__main__":
    main()
