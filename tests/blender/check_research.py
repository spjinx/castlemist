"""Headless check of castlemist_research.py (G2-T10, sidecar version 2) on cm_research_fixture's
synthetic edge-case character.

    blender -b --factory-startup -P tests/blender/check_research.py -- \
        <tools/blender/castlemist_research.py> <fixture dir> [reject]

<fixture dir> holds SentinelDir/research.glb + research.research.json and expected.json (written
by cm_research_fixture straight from tests/research_synthetic.h).

Default mode runs the script's headless entry point (import, save <fixture dir>/research.blend),
reopens the saved .blend, then checks, by joint and clip index (never by name):
  * every sidecar joint row is exactly one distinct bone (duplicate, sanitised-colliding, empty
    and over-long names included); the bones' vertex groups followed the restored names
  * every actionpoint is a labelled empty on its own joint's bone at that bone's rest head
  * one action per emitted clip, the two same-named clips apart, each an asset with its GW2
    properties; stance and loop only where the sidecar has them, otherwise "not known" with a
    reason; ambiguity recorded; on Blender 4.4+ the action slot comes from the NLA strip
  * frame 0 of the zero-pose clip puts every joint at its bind position within 1e-3 (rest pose
    and the GW2 bind converted the documented way); the moving clip moves; the two same-named
    clips pose the rig differently
  * every research map is a packed image whose bytes are the .glb's image bytes and whose
    pixels are the fixture's colour, the two maps without a glTF slot included
  * no sentinel name or path in the text block or anywhere in the saved .blend's bytes
Reject mode: a sidecar with another .glb's hash, an unsupported version, and a .glb changed
after export must each stop the script before the scene is touched.
Prints RESEARCH OK, or RESEARCH FAIL <why>.
"""
import importlib.util
import json
import os
import shutil
import sys

import bpy
from mathutils import Quaternion, Vector


def gw2_to_blender(p, unit):
    """GW2 model space -> Blender world: castlemist's mirror X and root turn
    (glTF xyzw 0, -0.7071, 0.7071, 0), then the glTF importer's Y-up -> Z-up."""
    g = Quaternion((0.0, 0.0, -0.70710678, 0.70710678)) @ Vector((-p[0], p[1], p[2]))  # wxyz
    return Vector((g.x, -g.z, g.y)) * unit


def assign(arm, act):
    """Plays `act` on the rig, in the slot its NLA strip plays (Blender 4.4+)."""
    ad = arm.animation_data or arm.animation_data_create()
    slot = None
    for t in ad.nla_tracks:
        for s in t.strips:
            if s.action == act and getattr(s, "action_slot", None) is not None:
                slot = s.action_slot
    ad.use_nla = False
    ad.action = act
    if hasattr(ad, "action_slot"):
        if slot is None or act.get("gw2_action_slot") != slot.identifier:
            raise SystemExit("action %s: no NLA strip slot matching gw2_action_slot" % act.name)
        ad.action_slot = slot


def load_script(path):
    spec = importlib.util.spec_from_file_location("castlemist_research", path)
    cr = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cr)
    return cr


def reject_mode(cr, fixture, exp):
    glb = os.path.join(fixture, exp["glb"])
    side_path = os.path.join(fixture, exp["sidecar"])
    with open(side_path, "rb") as f:
        side = json.loads(f.read().decode("utf-8"))
    root = os.path.join(fixture, "reject")
    shutil.rmtree(root, ignore_errors=True)
    fails = []
    cases = {
        "foreign": (dict(side, glb=dict(side["glb"], sha256="0" * 64)), None, "does not belong"),
        "version": (dict(side, version=1), None, "version"),
        "stale": (side, b"\0\0\0\0", "does not belong"),
    }
    for name, (sj, extra, want) in cases.items():
        d = os.path.join(root, name)
        os.makedirs(d)
        g = os.path.join(d, "research.glb")
        shutil.copyfile(glb, g)
        if extra:
            with open(g, "ab") as f:
                f.write(extra)
        with open(os.path.join(d, "research.research.json"), "wb") as f:
            f.write(json.dumps(sj).encode("utf-8"))
        bpy.ops.wm.read_homefile(use_empty=True)
        marker = bpy.data.objects.new("marker", None)
        bpy.context.scene.collection.objects.link(marker)
        try:
            cr.main([g, os.path.join(d, "out.blend")])
            fails.append("%s: accepted" % name)
        except SystemExit as e:
            msg = str(e)
            print("REJECT %s: %s" % (name, msg))
            if want not in msg:
                fails.append("%s: %s" % (name, msg))
        if "marker" not in bpy.data.objects or any(o.type == 'ARMATURE' for o in bpy.data.objects):
            fails.append("%s: the scene was touched" % name)
        if os.path.exists(os.path.join(d, "out.blend")):
            fails.append("%s: a .blend was written" % name)
    print("RESEARCH FAIL " + "; ".join(fails) if fails else "RESEARCH OK")


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(args) not in (2, 3):
        raise SystemExit("usage: check_research.py -- <castlemist_research.py> <fixture dir> [reject]")
    cr = load_script(args[0])
    fixture = args[1]
    with open(os.path.join(fixture, "expected.json"), "rb") as f:
        exp = json.loads(f.read().decode("utf-8"))
    if len(args) == 3:
        return reject_mode(cr, fixture, exp)

    glb = os.path.join(fixture, exp["glb"])
    with open(os.path.join(fixture, exp["sidecar"]), "rb") as f:
        side = json.loads(f.read().decode("utf-8"))
    with open(glb, "rb") as f:
        doc, binc = cr.read_glb(f.read())
    blend = os.path.join(fixture, "research.blend")  # outside SentinelDir: its own path is no leak
    if os.path.exists(blend):
        os.remove(blend)
    archive_commit = os.environ.get("CASTLEMIST_TEST_ARCHIVE_COMMIT")
    importer_args = [glb, blend]
    if archive_commit:
        importer_args += ["--commit", archive_commit]
    cr.main(importer_args)
    bpy.ops.wm.open_mainfile(filepath=blend)  # everything below reads the saved file
    fails = []
    unit = float(exp["unitScale"])
    tol = 1e-3

    for name in ("Rig", "Body", "Pieces", "Weapons", "Attachment Points", "Pieces/Coat"):
        if name not in bpy.data.collections:
            fails.append("collection " + name)
    rig = bpy.data.collections.get("Rig")
    arms = [o for o in (rig.objects if rig else []) if o.type == 'ARMATURE']
    if len(arms) != 1:
        print("RESEARCH FAIL armatures in Rig: %d" % len(arms))
        return
    arm = arms[0]

    # Joints: one distinct bone per row, by index.
    n = len(exp["joints"])
    bone_of = {}
    for b in arm.data.bones:
        if "gw2_index" not in b:
            fails.append("bone %s without gw2_index" % b.name)
            continue
        if b["gw2_index"] in bone_of:
            fails.append("two bones for joint %d" % b["gw2_index"])
        bone_of[b["gw2_index"]] = b
    print("JOINTS %d bones=%d sidecar=%d mapped=%d" % (n, len(arm.data.bones), len(side["joints"]), len(bone_of)))
    if len(arm.data.bones) != n or sorted(bone_of) != list(range(n)) or len(side["joints"]) != n:
        fails.append("joints mapped %s of %d" % (sorted(bone_of), n))
    for j in exp["joints"]:
        b = bone_of.get(j["index"])
        if b is None:
            continue
        if b.get("gw2_name") != j["name"]:
            fails.append("joint %d gw2_name %r != %r" % (j["index"], b.get("gw2_name"), j["name"]))
        row = side["joints"][j["index"]]
        if b.get("gw2_gltf_node") != row["gltfNode"]:
            fails.append("joint %d glTF node" % j["index"])
        for prop, k in (("gw2_bind_inv_world", 16), ("gw2_local_quat", 4), ("gw2_local_pos", 3)):
            if prop not in b or len(b[prop]) != k:
                fails.append("bone %s %s" % (b.name, prop))
        if not str(b.get("gw2_token", "")).startswith("0x"):
            fails.append("bone %s token" % b.name)
    names = {i: b.name for i, b in bone_of.items()}
    print("NAMES 7=%r 8=%r 9=%r 10=%r 11=%r 13=%d bytes" % (names.get(7), names.get(8), names.get(9), names.get(10),
                                                         names.get(11), len(names.get(13, "").encode())))
    if names.get(0) != "bone:Root" or names.get(7) != "bone:Dup" or names.get(8) != "bone:Dup.001" \
            or names.get(11) != "joint_11" or not names.get(13, "").startswith("bone:LLL"):
        fails.append("restored names %r" % names)
    body = bpy.data.objects.get("Body_0")
    if body is None or not {g.name for g in body.vertex_groups} <= set(names.values()):
        fails.append("Body_0 vertex groups do not follow the bone names")

    rest = {i: (arm.matrix_world @ b.head_local) for i, b in bone_of.items()}
    worst_rest = max((rest[j["index"]] - gw2_to_blender(j["bindWorldPos"], unit)).length
                     for j in exp["joints"] if j["index"] in rest)
    print("REST max_err=%.6g" % worst_rest)
    if worst_rest > tol:
        fails.append("rest pose off the GW2 bind by %g" % worst_rest)

    # Actionpoints: one empty per actionpoint joint, on that joint's own bone.
    ap_coll = bpy.data.collections.get("Attachment Points")
    empties = [o for o in (ap_coll.objects if ap_coll else []) if o.type == 'EMPTY']
    by_joint = {o.get("gw2_joint_index"): o for o in empties}
    print("ACTIONPOINTS %d empties=%d" % (len(exp["actionpoints"]), len(empties)))
    if len(empties) != len(exp["actionpoints"]) or sorted(by_joint) != sorted(exp["actionpoints"]):
        fails.append("actionpoint empties %s" % sorted(by_joint))
    for i in exp["actionpoints"]:
        e = by_joint.get(i)
        if e is None or i not in bone_of:
            continue
        if e.parent is not arm or e.parent_bone != bone_of[i].name or not e.show_name:
            fails.append("actionpoint empty %d parenting (%s)" % (i, e.parent_bone))
        d = (e.matrix_world.to_translation() - rest[i]).length
        if d > tol:
            fails.append("actionpoint empty %d off by %g" % (i, d))
    if len({e.parent_bone for e in empties}) != len(empties):
        fails.append("two actionpoint empties on one bone")

    # Actions: one per emitted clip, by clip index.
    acts = {a["gw2_clip_index"]: a for a in bpy.data.actions if "gw2_gltf_animation" in a}
    emitted = [c["index"] for c in exp["clips"] if c["emitted"]]
    print("ACTIONS %d emitted=%d sidecar=%d" % (len(acts), len(emitted), len(side["animations"])))
    if sorted(acts) != emitted or len(side["animations"]) != len(emitted):
        fails.append("actions for clips %s != %s" % (sorted(acts), emitted))
    for c in exp["clips"]:
        a = acts.get(c["index"])
        if a is None:
            continue
        if a.get("gw2_clip_name") != c["name"] or a.get("gw2_token") != c["token"]:
            fails.append("clip %d name/token %r %r" % (c["index"], a.get("gw2_clip_name"), a.get("gw2_token")))
        if a.asset_data is None or not a.use_fake_user:
            fails.append("action %s not an asset" % a.name)
        for prop in ("gw2_duration", "gw2_bank", "gw2_move_speed", "gw2_stance_known", "gw2_loop_known", "gw2_playback"):
            if prop not in a:
                fails.append("action %s %s" % (a.name, prop))
        if hasattr(bpy.types.NlaStrip, "action_slot") and "gw2_action_slot" not in a:
            fails.append("action %s has no slot" % a.name)
        for known, value, reason in (("gw2_stance_known", "gw2_stance", "gw2_stance_reason"),
                                     ("gw2_loop_known", "gw2_loop", "gw2_loop_reason")):
            if bool(a.get(known)) != (value in a) or (not a.get(known) and not a.get(reason)):
                fails.append("action %s %s without its value or reason" % (a.name, known))
    d1, d2 = exp["duplicateClips"]
    if d1 in acts and d2 in acts and (acts[d1] == acts[d2] or acts[d1]["gw2_clip_name"] != acts[d2]["gw2_clip_name"]):
        fails.append("duplicate clip names not kept apart")
    long_act = acts.get(exp["longClip"])
    if long_act is None or long_act["gw2_clip_name"] != exp["clips"][exp["longClip"]]["name"]:
        fails.append("long clip name")
    walk, zero = acts.get(exp["movingClip"]), acts.get(exp["zeroPoseClip"])
    wave = acts.get(d1)
    if walk is None or zero is None or wave is None:
        fails.append("zero/moving/wave clip missing")
    else:
        if walk.get("gw2_stance") != "u" or walk.get("gw2_loop") is not True or not walk.get("gw2_loop_source"):
            fails.append("walk stance/loop %r %r" % (walk.get("gw2_stance"), walk.get("gw2_loop")))
        if "gw2_stance" in zero or "gw2_loop" in zero or zero.get("gw2_stance_known") or zero.get("gw2_loop_known"):
            fails.append("zero pose got a stance or loop nothing backs")
        if not wave.get("gw2_playback_ambiguous") or wave.get("gw2_loop_known") \
                or "ambiguous" not in wave.get("gw2_loop_reason", ""):
            fails.append("wave ambiguity %r %r" % (wave.get("gw2_playback_ambiguous"), wave.get("gw2_loop_reason")))
        if abs(walk.get("gw2_move_speed", -1) - 260.0) > 1e-4:
            fails.append("walk move speed")

        # Zero pose at frame 0 = bind; the moving clip moves; the same-named clips differ.
        scene = bpy.context.scene
        heads = lambda: {i: (arm.matrix_world @ arm.pose.bones[b.name].head).copy() for i, b in bone_of.items()}
        assign(arm, zero)
        scene.frame_set(0)
        posed = heads()
        worst = max(max((posed[j["index"]] - rest[j["index"]]).length,
                        (posed[j["index"]] - gw2_to_blender(j["bindWorldPos"], unit)).length) for j in exp["joints"])
        print("ZEROPOSE frame0 max_err=%.6g" % worst)
        if worst > tol:
            fails.append("zero pose off the bind by %g" % worst)
        assign(arm, walk)
        scene.frame_set(int(round(scene.render.fps * 1.0)))
        travel = max((v - rest[i]).length for i, v in heads().items())
        print("MOVING max_travel=%.6g" % travel)
        if travel < 10 * unit:
            fails.append("the moving clip does not move the rig (%g)" % travel)
        poses = []
        for i in (d1, d2):
            assign(arm, acts[i])
            scene.frame_set(12)
            poses.append(heads()[6])  # the grip actionpoint, child of the turning hand
        apart = (poses[0] - poses[1]).length
        print("DUPLICATES apart=%.6g" % apart)
        if apart < 0.1 * unit:
            fails.append("the two same-named clips pose the rig alike (%g)" % apart)
        assign(arm, zero)
        scene.frame_set(0)

    # Maps: every research map packed with the .glb's own bytes and the fixture's colour.
    imgs = {}
    for im in bpy.data.images:
        for i in (im.get("gw2_glb_images") or []):
            if i in imgs:
                fails.append("glTF image %d on two Blender images" % i)
            imgs[i] = im
    colour = {m["texture"]: m["rgba"] for m in exp["maps"]}
    want = {mp["image"]: mp for mt in side["materials"] for mp in mt["maps"] if mp.get("image") is not None}
    print("MAPS %d images=%d" % (len(want), len(imgs)))
    if sorted(imgs) != sorted(want) or len(want) != len(exp["maps"]):
        fails.append("map images %s != %s" % (sorted(imgs), sorted(want)))
    for idx, mp in want.items():
        im = imgs.get(idx)
        if im is None:
            continue
        if im.packed_file is None or bytes(im.packed_file.data) != cr.image_bytes(doc, binc, idx):
            fails.append("image %d not packed with the .glb's bytes" % idx)
            continue
        px = list(im.pixels[:4])
        rgba = colour.get(mp["texture"])
        if rgba is None or any(abs(px[k] - rgba[k] / 255.0) > 1.5 / 255.0 for k in range(4)):
            fails.append("image %d colour %s != %s" % (idx, [round(x * 255) for x in px], rgba))
        roles = json.loads(im.get("gw2_roles", "[]"))
        if not any(r["image"] == idx and r["role"] == mp["role"] for r in roles) or not im.use_fake_user                 or (mp.get("fileId") and im.get("gw2_file_id") != mp["fileId"]):
            fails.append("image %d roles/fileId %r %r" % (idx, roles, im.get("gw2_file_id")))
    same = [mp["image"] for mt in side["materials"] for mp in mt["maps"] if mp["role"] in exp["sameBytesRoles"]]
    print("SAME BYTES images=%s blender=%s" % (same, sorted({imgs[i].name for i in same if i in imgs})))
    if len(same) != 2 or same[0] == same[1] or any(i not in imgs for i in same)             or list(imgs[same[0]].get("gw2_glb_images", [])) != sorted(same):
        fails.append("identical-bytes maps: %s" % same)
    mat = bpy.data.materials.get("CharacterAtlas")
    nodes = {n.image.get("gw2_role") for n in (mat.node_tree.nodes if mat and mat.node_tree else [])
             if n.type == 'TEX_IMAGE' and n.image is not None}
    for role in exp["unwiredRoles"]:
        if role not in nodes:
            fails.append("no image node for the unwired %s map" % role)
    if mat is None or "gw2_maps" not in mat:
        fails.append("material gw2_maps")
    # One image on the wired diffuse (UV0) and on an unwired layer (UV1): only the diffuse
    # claims the slot, and the layer still gets its own preview node on that image.
    rows = [mp for mt in side["materials"] for mp in mt["maps"]]
    shared = [mp for mp in rows if mp["role"] == exp["sharedImageUnwiredRole"]]
    diffuse = [mp for mp in rows if mp["slot"] == "diffuse"]
    if len(shared) != 1 or not diffuse or shared[0]["image"] != diffuse[0]["image"] or shared[0]["gltfSlots"]             or diffuse[0]["gltfSlots"] != ["baseColor"]:
        fails.append("shared-image rows: %s / %s" % (shared, diffuse[:1]))
    else:
        node = mat.node_tree.nodes.get("gw2_map_%s" % shared[0]["slot"]) if mat and mat.node_tree else None
        print("SHARED IMAGE slot=%s node=%s" % (shared[0]["slot"], node.name if node else None))
        if node is None or node.image is None or imgs.get(shared[0]["image"]) is not node.image:
            fails.append("no preview node for the unwired map sharing the diffuse image")
    # The unnamed mesh: by the sidecar's name, never the file stem.
    um = exp["unnamedMesh"]
    o = bpy.data.objects.get(um["object"])
    print("UNNAMED MESH %s" % (o.name if o else None))
    if o is None or o.get("gw2_mesh_index") != um["index"]:
        fails.append("unnamed mesh %r not imported as %s" % (um, um["object"]))

    # Meshes, pieces and weapons with their source ids.
    coat = bpy.data.objects.get("Coat_1")
    if coat is None or coat.users_collection[0].name != "Pieces/Coat" or coat.get("gw2_skin_id") != 4242 \
            or list(coat.get("gw2_file_ids", [])) != [9001, 9002] or "Abyss" not in coat.get("gw2_dyes", ""):
        fails.append("Coat_1 piece properties")
    sword = bpy.data.objects.get("WeaponA1_2")
    if sword is None or sword.users_collection[0].name != "Weapons" or sword.get("gw2_skin_id") != 4343:
        fails.append("WeaponA1_2 in Weapons")
    if body is None or body.users_collection[0].name != "Body" or not body.data.shape_keys \
            or "Jaw Width+" not in body.data.shape_keys.key_blocks:
        fails.append("Body_0 in Body with its shape key")

    # Scene properties; privacy: no sentinel in the text block, the settings or the file's bytes.
    sc = bpy.context.scene
    for key, val in (("castlemist_race", exp["race"]), ("castlemist_gender", exp["gender"]),
                     ("castlemist_units", "metres" if unit != 1.0 else "gw2"),
                     ("castlemist_glb_sha256", side["glb"]["sha256"]), ("castlemist_sidecar_version", 2)):
        if sc.get(key) != val:
            fails.append("scene %s=%r" % (key, sc.get(key)))
    recorded_commit = sc.get("castlemist_commit")
    if not recorded_commit or (archive_commit and recorded_commit != archive_commit):
        fails.append("source commit")
    if sc.get("blender_version") != bpy.app.version_string:
        fails.append("Blender version")
    settings = json.loads(sc.get("castlemist_import_settings", "{}"))
    if settings.get("arguments", {}).get("bone_heuristic") != "TEMPERANCE" or "glb" in settings or "sidecar" in settings:
        fails.append("import settings %r" % settings)
    if "castlemist_research.json" not in bpy.data.texts or arm.get("gw2_joint_count") != n:
        fails.append("sidecar text / armature props")
    text = bpy.data.texts["castlemist_research.json"].as_string() if "castlemist_research.json" in bpy.data.texts else ""
    with open(blend, "rb") as f:
        raw = f.read()
    for s in exp["sentinels"] + ["cmresimport"]:
        if s in text or s.encode("utf-8") in raw or s.encode("utf-16-le") in raw:
            fails.append("sentinel %r in the .blend" % s)
    if '"race": "Human"' not in text or "4242" not in text:
        fails.append("the text block lost the research data")
    if sc.render.fps != 30:
        fails.append("fps %d" % sc.render.fps)

    print("RESEARCH FAIL " + "; ".join(fails) if fails else "RESEARCH OK")


main()
