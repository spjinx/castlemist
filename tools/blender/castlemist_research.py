"""castlemist -> Blender research file: a `character-assemble --research` export as an annotated .blend.

Headless:
    blender -b --factory-startup -P castlemist_research.py -- <in.glb> [out.blend]
            [--sidecar <in.research.json>] [--commit <sha>]
Or interactively: Scripting tab > open this file > set GLB / BLEND below > Run Script
(it imports into the open file and saves it as BLEND).

Input: the .glb and the `<stem>.research.json` sidecar `gw2dat_cli character-assemble
--research` writes beside it (G2-T10, sidecar version 2). Blender 4.1 or newer.

Before anything is imported, the sidecar must be version 2 and name this exact .glb: its
SHA-256 and size must match the file's, or the script stops (a stale or foreign sidecar
would attach another character's equipment, dyes and clip data).

Identity is by glTF index, never by name: the .glb is imported from a temporary copy in
which every joint node and every animation carries a unique index name; the script then
maps each sidecar joint row to its bone and each clip to its action by that index, and
restores the names the .glb holds (Blender suffixes clashes ".001" and cuts names at 63
bytes; the full GW2 name stays in gw2_name / gw2_clip_name).

What it builds (nothing is folded, pruned or re-posed):
  * collections: Rig (the armature), Body (bare body, head, hair, beard, undergarments),
    Pieces > Pieces/<slot> (each armor piece, the back item), Weapons, Attachment Points
  * the armature; every bone carries its joint's GW2 data: gw2_index, gw2_name,
    gw2_gltf_node, gw2_gltf_name, gw2_parent, gw2_token (token64, hex string: an
    ID-property int is 32-bit), gw2_actionpoint, gw2_bind_pos, gw2_local_pos,
    gw2_local_quat (xyzw), gw2_local_scale_shear (3x3 row-major) and gw2_bind_inv_world
    (the row-major model-to-bone bind matrix), all in GW2 space as the dat stores them;
    every sidecar joint row maps to exactly one distinct bone, or the script stops
  * every actionpoint joint stays a bone and also gets a labelled empty ("AP <joint>")
    parented to that joint's own bone at its rest head, in Attachment Points
  * every clip the .glb animates is an Action, marked as an asset, with fake user, its
    NLA track muted: gw2_clip_name, gw2_gltf_name, gw2_gltf_animation, gw2_clip_index,
    gw2_token, gw2_duration, gw2_tracks, gw2_bank, gw2_move_speed and gw2_action_slot
    (Blender 4.4+: the slot its NLA strip plays); stance and loop from the animator plan
    and emote table: gw2_stance / gw2_loop where known, otherwise gw2_stance_known /
    gw2_loop_known False with gw2_stance_reason / gw2_loop_reason (never guessed);
    gw2_loop_source, gw2_playback_ambiguous and gw2_playback (JSON: every use)
  * shape keys and the maps the glTF importer wires; every other research map the
    sidecar lists (glTF has no slot for most extra layers) is loaded from the .glb by
    its image index, packed, and placed as an unconnected image node; each image keeps
    gw2_glb_image, gw2_glb_images (every glTF image with these bytes), gw2_file_id,
    gw2_role and gw2_roles (JSON, every map it serves); each material gw2_maps
  * scene custom properties: castlemist_race, castlemist_gender, castlemist_profession,
    castlemist_units, castlemist_commit (when known), blender_version,
    castlemist_glb_sha256, castlemist_import_settings (the exact importer arguments,
    JSON; file names only when the export recorded identity) and the sidecar as the
    text block "castlemist_research.json"; each mesh object: gw2_group, gw2_mesh_index,
    gw2_material and, for a manifest piece, gw2_slot, gw2_skin_id, gw2_skin_name,
    gw2_item_id, gw2_file_ids and gw2_dyes (JSON)
  * the scene runs at 30 fps (GW2 clips are authored at 30)

Prints CASTLEMIST_RESEARCH_OK <out.blend> when done.
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

import bpy

GLB = ""    # interactive use: path to the research .glb
BLEND = ""  # interactive use: where to save the .blend

SCRIPT_VERSION = 2
SIDECAR_VERSION = 2  # the only sidecar version this script reads

JOINT_TAG = "castlemist_joint_%d"  # glTF node index, for the import only
ANIM_TAG = "castlemist_anim_%d"    # glTF animation index, for the import only

# glTF importer arguments, all given explicitly; recorded in castlemist_import_settings.
IMPORT_SETTINGS = {
    "import_pack_images": True,
    "merge_vertices": False,
    "import_shading": 'NORMALS',
    "bone_heuristic": 'TEMPERANCE',
    "guess_original_bind_pose": True,
    "import_webp_texture": False,
    "import_unused_materials": False,
    "import_scene_extras": True,
    "import_scene_as_collection": False,
    "import_select_created_objects": True,
    "import_merge_material_slots": True,
    "disable_bone_shape": False,
    "bone_shape_scale_factor": 1.0,
    "export_import_convert_lighting_mode": 'SPEC',
    "loglevel": 0,
}

WEAPON_PREFIXES = ("Weapon", "Aquatic")
BODY_GROUPS = ("Body", "Hair", "Beard", "Undergarments")


def sidecar_for(glb):
    return os.path.splitext(glb)[0] + ".research.json"


def git_commit():
    """The castlemist commit this script is in, or None (not a git checkout, no git)."""
    here = os.path.dirname(os.path.abspath(__file__))
    try:
        out = subprocess.run(["git", "-c", "safe.directory=*", "-C", here, "rev-parse", "HEAD"],
                             capture_output=True, text=True, timeout=20)
    except (OSError, subprocess.SubprocessError):
        return None
    sha = out.stdout.strip()
    return sha if out.returncode == 0 and len(sha) >= 7 else None


# ------------------------------------------------------------------ the .glb container

def read_glb(data):
    """(document, BIN chunk bytes) of a .glb."""
    if len(data) < 20 or data[:4] != b"glTF":
        raise SystemExit("not a .glb")
    _, _, length = struct.unpack_from("<III", data, 0)
    off, doc, binc = 12, None, b""
    while off + 8 <= min(length, len(data)):
        clen, ctype = struct.unpack_from("<II", data, off)
        chunk = data[off + 8:off + 8 + clen]
        if ctype == 0x4E4F534A:
            doc = json.loads(chunk.decode("utf-8"))
        elif ctype == 0x004E4942:
            binc = bytes(chunk)
        off += 8 + clen
    if doc is None:
        raise SystemExit("the .glb has no JSON chunk")
    return doc, binc


def write_glb(doc, binc):
    js = json.dumps(doc, separators=(",", ":")).encode("utf-8")
    js += b" " * (-len(js) % 4)
    out = struct.pack("<II", len(js), 0x4E4F534A) + js
    if binc:
        b = binc + b"\0" * (-len(binc) % 4)
        out += struct.pack("<II", len(b), 0x004E4942) + b
    return struct.pack("<III", 0x46546C67, 2, 12 + len(out)) + out


def image_bytes(doc, binc, index):
    """The embedded bytes of glTF image `index`, or None."""
    images = doc.get("images", [])
    if not isinstance(index, int) or not 0 <= index < len(images):
        return None
    bv = images[index].get("bufferView")
    if bv is None:
        return None
    view = doc["bufferViews"][bv]
    start = view.get("byteOffset", 0)
    return binc[start:start + view["byteLength"]]


def load_verified(glb, sidecar):
    """The sidecar and the .glb's bytes, after checking the sidecar is a supported version
    and names exactly this file. Raises SystemExit on any mismatch; touches no scene data."""
    with open(sidecar, "rb") as f:
        side = json.loads(f.read().decode("utf-8"))
    if not isinstance(side, dict) or side.get("format") != "castlemist-research":
        raise SystemExit("%s is not a castlemist research sidecar" % os.path.basename(sidecar))
    if side.get("version") != SIDECAR_VERSION:
        raise SystemExit("research sidecar version %r is not supported (this script reads version %d)"
                         % (side.get("version"), SIDECAR_VERSION))
    with open(glb, "rb") as f:
        data = f.read()
    want = (side.get("glb") or {})
    digest = hashlib.sha256(data).hexdigest()
    if want.get("sha256") != digest or want.get("bytes") != len(data):
        raise SystemExit("the sidecar does not belong to this .glb (SHA-256 %s, %d bytes; the sidecar names %s, %s bytes)"
                         % (digest, len(data), want.get("sha256"), want.get("bytes")))
    return side, data


# ------------------------------------------------------------------ scene helpers

def collection(name, parent=None):
    c = bpy.data.collections.get(name)
    if c is None:
        c = bpy.data.collections.new(name)
    parent = parent or bpy.context.scene.collection
    if c.name not in parent.children:
        parent.children.link(c)
    return c


def move_to(obj, coll):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    coll.objects.link(obj)


def group_of(obj_name, meshes_by_node):
    m = meshes_by_node.get(obj_name)
    if m is None and "." in obj_name:  # Blender's ".001" on a clash
        m = meshes_by_node.get(obj_name.rsplit(".", 1)[0])
    if m is not None:
        return m["group"] or obj_name, m
    base = obj_name.rsplit("_", 1)[0] if "_" in obj_name else obj_name
    return base, None


def importer_args():
    """IMPORT_SETTINGS limited to the arguments this Blender's importer has."""
    props = {p.identifier for p in bpy.ops.import_scene.gltf.get_rna_type().properties}
    used = {k: v for k, v in IMPORT_SETTINGS.items() if k in props}
    skipped = sorted(k for k in IMPORT_SETTINGS if k not in props)
    return used, skipped


def set_bone_props(bone, j):
    bone["gw2_index"] = int(j["index"])
    bone["gw2_name"] = j["name"]
    bone["gw2_gltf_node"] = int(j["gltfNode"])
    bone["gw2_gltf_name"] = j.get("gltfName") or ""
    bone["gw2_parent"] = int(j["parent"])
    bone["gw2_token"] = j["token"]
    bone["gw2_actionpoint"] = bool(j["actionpoint"])
    bone["gw2_bind_pos"] = [float(x) for x in j["bindPos"]]
    bone["gw2_local_pos"] = [float(x) for x in j["localPos"]]
    bone["gw2_local_quat"] = [float(x) for x in j["localQuat"]]
    bone["gw2_local_scale_shear"] = [float(x) for x in j["localScaleShear"]]
    bone["gw2_bind_inv_world"] = [float(x) for x in j["invWorld"]]


def set_action_props(act, c, slot):
    act["gw2_clip_name"] = c["name"]
    act["gw2_gltf_name"] = c.get("gltfName") or ""
    act["gw2_clip_index"] = int(c["index"])
    act["gw2_gltf_animation"] = int(c["gltfAnimation"])
    act["gw2_duration"] = float(c["duration"])
    act["gw2_tracks"] = int(c["tracks"])
    if slot is not None:
        act["gw2_action_slot"] = slot
    for key, prop, conv in (("token", "gw2_token", str), ("bank", "gw2_bank", int),
                            ("moveSpeed", "gw2_move_speed", float)):
        if c.get(key) is not None:
            act[prop] = conv(c[key])
    pb = c.get("playback") or {}
    # Stance and loop: a value only where the sidecar has one; otherwise "not known" and why.
    if pb.get("stance") is not None:
        act["gw2_stance"] = str(pb["stance"])
    act["gw2_stance_known"] = pb.get("stance") is not None
    if pb.get("stanceReason"):
        act["gw2_stance_reason"] = str(pb["stanceReason"])
    if pb.get("loop") is not None:
        act["gw2_loop"] = bool(pb["loop"])
    act["gw2_loop_known"] = pb.get("loop") is not None
    for key, prop in (("loopReason", "gw2_loop_reason"), ("loopSource", "gw2_loop_source"),
                      ("ambiguity", "gw2_playback_ambiguity")):
        if pb.get(key):
            act[prop] = str(pb[key])
    act["gw2_playback_ambiguous"] = bool(pb.get("ambiguous", False))
    act["gw2_playback"] = json.dumps(pb.get("uses", []))
    if act.asset_data is None:
        act.asset_mark()
    ad = act.asset_data
    if ad is not None:
        ad.description = "GW2 clip %s (token %s)" % (c["name"], c.get("token", "unknown"))
        tags = ["castlemist", "gw2"]
        if pb.get("stance"):
            tags += ["stance " + s for s in str(pb["stance"])]
        if pb.get("loop") is not None:
            tags.append("loop" if pb["loop"] else "once")
        for tag in tags:
            if tag not in ad.tags:
                ad.tags.new(tag)
    act.use_fake_user = True


def strip_slot(strip):
    """The identifier of the action slot an NLA strip plays (Blender 4.4+), else None."""
    slot = getattr(strip, "action_slot", None)
    return getattr(slot, "identifier", None) if slot is not None else None


# ------------------------------------------------------------------ the import

def import_research(glb, sidecar=None, commit=None):
    """Imports `glb` with its sidecar into the open file. Returns a summary dict."""
    sidecar = sidecar or sidecar_for(glb)
    side, data = load_verified(glb, sidecar)  # before anything touches the scene
    doc, binc = read_glb(data)
    joints = side.get("joints", [])
    clips = [c for c in side.get("clips", []) if c.get("gltfAnimation") is not None]
    nodes = doc.get("nodes", [])
    anims = doc.get("animations", [])
    for j in joints:
        n = j.get("gltfNode")
        if not isinstance(n, int) or not 0 <= n < len(nodes):
            raise SystemExit("joint %d has no glTF node in this .glb" % j.get("index", -1))
    if len({j["gltfNode"] for j in joints}) != len(joints):
        raise SystemExit("two sidecar joints name one glTF node")
    for c in clips:
        if not 0 <= int(c["gltfAnimation"]) < len(anims):
            raise SystemExit("clip %d names glTF animation %r, which this .glb lacks" % (c["index"], c["gltfAnimation"]))

    # A copy whose joint nodes and animations carry their glTF index as their name.
    tagged = json.loads(json.dumps(doc))
    taken = {n.get("name") for n in tagged.get("nodes", [])} | {a.get("name") for a in tagged.get("animations", [])}
    for j in joints:
        tagged["nodes"][j["gltfNode"]]["name"] = JOINT_TAG % j["gltfNode"]
    for k, a in enumerate(tagged.get("animations", [])):
        a["name"] = ANIM_TAG % k
    # Mesh nodes by the sidecar's name: an unnamed mesh's "<file stem>_mesh<i>" becomes
    # "mesh_<i>" (nodeWithheld), so the file name never reaches the .blend.
    for m in side.get("meshes", []):
        n = m.get("gltfNode")
        if isinstance(n, int) and 0 <= n < len(nodes) and m.get("node"):
            tagged["nodes"][n]["name"] = m["node"]
    if any((JOINT_TAG % j["gltfNode"]) in taken for j in joints) or any((ANIM_TAG % k) in taken for k in range(len(anims))):
        raise SystemExit("the .glb already uses castlemist's import tag names")

    scene = bpy.context.scene
    scene.render.fps = int(side.get("conversion", {}).get("animFps", 30))
    scene.render.fps_base = 1.0
    before_objs = set(bpy.data.objects)
    args, skipped = importer_args()
    tmp = tempfile.mkdtemp(prefix="cmresimport")
    try:
        path = os.path.join(tmp, "import.glb")
        with open(path, "wb") as f:
            f.write(write_glb(tagged, binc))
        bpy.ops.import_scene.gltf(filepath=path, **args)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    new_objs = [o for o in bpy.data.objects if o not in before_objs]

    arms = [o for o in new_objs if o.type == 'ARMATURE']
    if len(arms) != 1:
        raise SystemExit("expected one armature in the .glb, found %d" % len(arms))
    arm = arms[0]
    arm.name = "GW2 Rig"
    arm.data.name = "GW2 Rig"

    rig = collection("Rig")
    body = collection("Body")
    pieces = collection("Pieces")
    weapons = collection("Weapons")
    aps = collection("Attachment Points")
    move_to(arm, rig)

    # Joints: each row to its own bone by glTF node index; then the .glb's names back.
    bone_of = {}
    for j in joints:
        b = arm.data.bones.get(JOINT_TAG % j["gltfNode"])
        if b is None or b in bone_of.values():
            raise SystemExit("joint %d (glTF node %d) has no bone of its own" % (j["index"], j["gltfNode"]))
        set_bone_props(b, j)
        bone_of[j["index"]] = b
    if len(arm.data.bones) != len(joints):
        raise SystemExit("the armature has %d bones for %d joints" % (len(arm.data.bones), len(joints)))
    for j in sorted(joints, key=lambda r: r["index"]):  # in joint order: the first of a name keeps it
        bone_of[j["index"]].name = j.get("gltfName") or j.get("name") or ("joint_%d" % j["index"])

    # Actionpoints: the bone, plus a labelled empty at its rest head, on the joint's own bone.
    unit = float(side.get("unitScale", 1.0))
    bpy.context.view_layer.update()
    for ap in side.get("actionpoints", []):
        b = bone_of[int(ap["joint"])]
        e = bpy.data.objects.new("AP " + ap["name"].split(":", 1)[-1], None)
        e.empty_display_type = 'ARROWS'
        e.empty_display_size = 3.0 * unit
        e.show_name = True
        aps.objects.link(e)
        e.parent = arm
        e.parent_type = 'BONE'
        e.parent_bone = b.name
        e.matrix_world = arm.matrix_world @ b.matrix_local
        e["gw2_joint"] = ap["name"]
        e["gw2_joint_index"] = int(ap["joint"])
        e["gw2_token"] = joints[int(ap["joint"])]["token"] if int(ap["joint"]) < len(joints) else ""

    # Meshes: by group into Body / Pieces/<slot> / Weapons, with their source ids.
    meshes_by_node = {m["node"]: m for m in side.get("meshes", [])}
    manifest = (side.get("source") or {}).get("manifest") or {}
    pieces_by_slot = {p.get("slot"): p for p in manifest.get("pieces", []) if isinstance(p, dict)}
    material_of = {}
    for o in new_objs:
        if o is arm or o.type == 'ARMATURE':
            continue
        if o.type != 'MESH':
            move_to(o, rig)
            continue
        group, m = group_of(o.name, meshes_by_node)
        if group in BODY_GROUPS:
            move_to(o, body)
        elif group.startswith(WEAPON_PREFIXES):
            move_to(o, weapons)
        else:
            move_to(o, collection("Pieces/" + group, pieces))
        o["gw2_group"] = group
        if m is not None:
            o["gw2_mesh_index"] = int(m["index"])
            o["gw2_material"] = int(m["material"])
            if o.active_material is not None:
                material_of.setdefault(int(m["material"]), o.active_material)
        p = pieces_by_slot.get(group)
        if p is not None:
            o["gw2_slot"] = group
            for key, prop in (("skin_id", "gw2_skin_id"), ("item_id", "gw2_item_id")):
                if isinstance(p.get(key), int):
                    o[prop] = p[key]
            if p.get("skin_name"):
                o["gw2_skin_name"] = p["skin_name"]
            if p.get("file_ids"):
                o["gw2_file_ids"] = [int(x) for x in p["file_ids"]]
            if p.get("dyes") is not None:
                o["gw2_dyes"] = json.dumps(p["dyes"])

    # Maps: every image a research map names, by glTF image index. The importer's own (the
    # wired slots) are found by their bytes; the rest are packed from the .glb here.
    by_bytes = {}
    for im in bpy.data.images:
        if im.packed_file is not None:
            by_bytes.setdefault(bytes(im.packed_file.data), im)
    image_of, roles_of = {}, {}
    for mt in side.get("materials", []):
        for mp in mt.get("maps", []):
            idx = mp.get("image")
            if idx is None:
                continue
            raw = image_bytes(doc, binc, int(idx))
            if raw is None:
                continue
            im = image_of.get(idx) or by_bytes.get(raw)
            if im is None:
                name = (doc["images"][idx].get("name") or "gw2_image_%d" % idx)
                im = bpy.data.images.new(name, max(1, int(mp.get("width") or 1)), max(1, int(mp.get("height") or 1)))
                im.pack(data=raw, data_len=len(raw))
                im.source = 'FILE'
                by_bytes[raw] = im
            im.use_fake_user = True  # an unwired map has no other user
            image_of[idx] = im
            roles_of.setdefault(idx, []).append({"image": idx, "material": mt.get("index"), "slot": mp.get("slot"),
                                                 "role": mp.get("role"), "uv": mp.get("uv"), "fileId": mp.get("fileId"),
                                                 "gltfSlots": mp.get("gltfSlots", [])})
    # glTF images with identical bytes (two generated maps alike) share one Blender image:
    # it lists every index and every role, none overwritten.
    indices_of = {}
    for idx, im in image_of.items():
        indices_of.setdefault(im.name, (im, []))[1].append(int(idx))
    for im, idxs in indices_of.values():
        idxs.sort()
        roles = [r for i in idxs for r in roles_of[i]]
        im["gw2_glb_image"] = idxs[0]
        im["gw2_glb_images"] = idxs
        im["gw2_role"] = roles[0]["role"] or ""
        im["gw2_uv"] = int(roles[0]["uv"] or 0)
        im["gw2_roles"] = json.dumps(roles)
        fid = next((r["fileId"] for r in roles if r.get("fileId")), None)
        if fid:
            im["gw2_file_id"] = int(fid)

    # Materials: the sidecar's map list, and an unconnected image node for each map no glTF slot took.
    for mt in side.get("materials", []):
        mat = material_of.get(int(mt["index"])) or bpy.data.materials.get(mt.get("gltfName") or mt.get("name") or "")
        if mat is None:
            continue
        mat["gw2_material_index"] = int(mt["index"])
        mat["gw2_material_file"] = int(mt.get("materialFile", 0))
        maps = []
        for mp in mt.get("maps", []):
            im = image_of.get(mp.get("image"))
            maps.append(dict(mp, blenderImage=im.name if im else None))
            if im is None or mp.get("gltfSlots") or not mat.use_nodes or mat.node_tree is None:
                continue
            nt = mat.node_tree
            # One preview node per unwired map, by the map's own slot: an image another
            # (wired) map shares still gets its node for this map's role and UV set.
            if nt.nodes.get("gw2_map_%s" % mp.get("slot")) is not None:
                continue
            node = nt.nodes.new("ShaderNodeTexImage")
            node.image = im
            node.label = "GW2 %s (UV%d, no glTF slot)" % (mp.get("role"), int(mp.get("uv") or 0))
            node.name = "gw2_map_%s" % mp.get("slot")
            node.location = (-900, -300 * len([n for n in nt.nodes if n.name.startswith("gw2_map_")]))
        mat["gw2_maps"] = json.dumps(maps)

    # Actions: each glTF animation by index (its NLA track carries the tag), named back.
    found = {}
    if arm.animation_data is not None:
        for t in arm.animation_data.nla_tracks:
            for s in t.strips:
                if s.action is not None:
                    found.setdefault(t.name, (t, s))
    matched, unmatched = 0, []
    for c in clips:
        k = int(c["gltfAnimation"])
        hit = found.get(ANIM_TAG % k)
        if hit is None:  # older importers: the action itself is "<animation>_<object>"
            act = next((a for a in bpy.data.actions if a.name == ANIM_TAG % k or a.name.startswith(ANIM_TAG % k + "_")), None)
            if act is None:
                unmatched.append(c["index"])
                continue
            track, slot = None, None
        else:
            track, strip = hit
            act, slot = strip.action, strip_slot(strip)
        name = c.get("gltfName") or c["name"] or ("Clip_%d" % c["index"])
        act.name = name
        if track is not None:
            track.name = name
        set_action_props(act, c, slot)
        matched += 1
    # The rig rests in its bind pose: no active action, every clip's NLA track muted.
    ad = arm.animation_data
    if ad is not None:
        ad.action = None
        for t in ad.nla_tracks:
            t.mute = True
    longest = max((c["duration"] for c in clips), default=0.0)
    scene.frame_start = 0
    scene.frame_end = max(1, int(round(longest * scene.render.fps)))

    # Who, from what, how (file names only when the export recorded identity).
    identity = bool((side.get("privacy") or {}).get("identity"))
    scene["castlemist_research_version"] = SCRIPT_VERSION
    scene["castlemist_sidecar_version"] = int(side["version"])
    scene["castlemist_glb_sha256"] = side["glb"]["sha256"]
    scene["castlemist_units"] = side.get("units", "gw2")
    scene["castlemist_unit_scale"] = unit
    for key in ("race", "gender", "profession"):
        if manifest.get(key):
            scene["castlemist_" + key] = manifest[key]
    src = side.get("source") or {}
    if src.get("raceKey"):
        scene["castlemist_race_key"] = src["raceKey"]
    if isinstance(src.get("skeletonFile"), int):
        scene["castlemist_skeleton_file"] = src["skeletonFile"]
    commit = commit or git_commit()
    if commit:
        scene["castlemist_commit"] = commit
    scene["blender_version"] = bpy.app.version_string
    settings = {"importer": "import_scene.gltf", "arguments": args, "notAvailable": skipped,
                "fps": scene.render.fps, "glbSha256": side["glb"]["sha256"], "identity": identity,
                "script": "castlemist_research.py", "scriptVersion": SCRIPT_VERSION}
    if identity:
        settings["glb"] = os.path.basename(glb)
        settings["sidecar"] = os.path.basename(sidecar)
    scene["castlemist_import_settings"] = json.dumps(settings, sort_keys=True)
    text = bpy.data.texts.get("castlemist_research.json") or bpy.data.texts.new("castlemist_research.json")
    text.from_string(json.dumps(side, indent=2))
    for key in ("castlemist_race", "castlemist_gender", "castlemist_race_key", "castlemist_commit"):
        if key in scene:
            arm[key] = scene[key]
    arm["gw2_joint_count"] = len(joints)
    arm["gw2_units"] = side.get("units", "gw2")

    return {"armature": arm.name, "joints": len(joints), "bones": len(arm.data.bones),
            "actions": matched, "unmatched_clips": unmatched, "clips": len(clips),
            "actionpoints": len(side.get("actionpoints", [])), "images": len(indices_of)}


def main(argv):
    args = list(argv)
    opts = {}
    for flag in ("--sidecar", "--commit"):
        if flag in args:
            i = args.index(flag)
            if i + 1 >= len(args):
                raise SystemExit(flag + " needs a value")
            opts[flag[2:]] = args[i + 1]
            del args[i:i + 2]
    src = args[0] if args else GLB
    if not src:
        raise SystemExit("usage: blender -b -P castlemist_research.py -- <in.glb> [out.blend] "
                         "[--sidecar <json>] [--commit <sha>]")
    out = args[1] if len(args) > 1 else (BLEND or os.path.splitext(src)[0] + ".blend")
    load_verified(src, opts.get("sidecar") or sidecar_for(src))  # a mismatch stops before the scene is reset
    if bpy.app.background:  # headless: start from an empty file
        bpy.ops.wm.read_homefile(use_empty=True)
    summary = import_research(src, opts.get("sidecar"), opts.get("commit"))
    print("CASTLEMIST_RESEARCH", json.dumps(summary, sort_keys=True))
    bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(out))
    print("CASTLEMIST_RESEARCH_OK", out)
    return out


if __name__ == "__main__":
    main(sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
