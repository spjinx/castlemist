"""Headless check of castlemist_world.py --import's material switches, on a copy
of the synthetic world export whose manifest names a dark-decal material and a
UV scroll, and a sky with an equirect (the synthetic export itself has none).

    blender -b --factory-startup -P tests/blender/check_world_extras.py -- \
        <tools/blender/castlemist_world.py> <fixture dir> <scratch dir>

<scratch dir> is replaced by the copy. Prints DARK_DECAL <n>, UV_SCROLL <u> <v>
(the Mapping location at one second), SKY <image>, SUN <direction> and VARIANTS <n>
dark=<d> (Task 15d: a dark decal on one of two models sharing a material key), SWAPPED <n>
(one placement with its own texture), PLANT_COLOURS <n> (points with a colour of their own) and MESH_COLOUR
(the mesh colour is out of a material) and EFFECT_COLOUR [kept, dropped] (it stays where the shader takes the
opacity from it) and COLOUR_LAYERS (a second colour texture), DECAL_NORMAL <lowest z> and MODEL_NORMAL <degrees>
<degrees posed> (the farthest a corner's normal is from its own after the bake), then EXTRAS OK, or EXTRAS FAIL <why>.
"""
import importlib.util
import json
import math
import os
import shutil
import struct
import sys

import bpy
from mathutils import Matrix, Vector


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(args) != 3:
        raise SystemExit("usage: check_world_extras.py -- <castlemist_world.py> <fixture> <scratch>")
    script, fixture, scratch = args
    spec = importlib.util.spec_from_file_location("castlemist_world", script)
    cw = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cw)

    shutil.rmtree(scratch, ignore_errors=True)
    shutil.copytree(fixture, scratch, ignore=shutil.ignore_patterns("*.fbx", "blender.log"))
    path = os.path.join(scratch, "manifest.json")
    with open(path, "rb") as f:
        man = json.loads(f.read().decode("utf-8"))
    mat = "Mat_58246"   # model 101's one material
    man["models"][0]["darkDecalMaterials"] = [mat]
    man["models"][0]["uvScroll"] = [{"material": mat, "uvIndex": 0, "scroll": [0.25, 0.5]}]
    # A 4 x 2 equirect where write_skybox puts the day mode's (spec D5).
    sky_rel = "sky/day/baked/equirect.png"
    os.makedirs(os.path.join(scratch, os.path.dirname(sky_rel)), exist_ok=True)
    img = bpy.data.images.new("equirect_fixture", 4, 2)
    img.filepath_raw = os.path.join(scratch, sky_rel)
    img.file_format = 'PNG'
    img.save()
    bpy.data.images.remove(img)
    man["sky"] = {"json": "sky/sky.json", "default": "day", "equirect": sky_rel}
    light = {"map": [100.0, 50.0, -20.0], "color": [1.0, 0.5, 0.25], "far": 200.0, "near": 0.0, "groupIndex": 0, "spot": False}
    man["mapLights"] = {"lights": [
        dict(light, state=0, strength=1.5), dict(light, state=1, strength=0.0),
        dict(light, state=0, strength=1.0, spot=True, mapDirection=[0.0, 0.0, 1.0], innerAngle=0.3, outerAngle=0.6)]}
    with open(path, "wb") as f:
        f.write(json.dumps(man, indent=2).encode("utf-8"))

    fails = []
    if not cw.import_world(scratch, verify=True):
        fails.append("verify")
    bpy.context.view_layer.update()
    lamps = [o for o in bpy.data.objects if o.type == 'LIGHT' and o.name.startswith("Map light")]
    print("LIGHTS %d" % len(lamps))
    if sorted(o.data.type for o in lamps) != ['POINT', 'SPOT']:
        fails.append("lights %r" % [o.data.type for o in lamps])
    for o in lamps:
        if (o.location - Vector((100.0, 50.0, 20.0))).length > 1e-3 or abs(o.data.cutoff_distance - 200.0) > 1e-3:
            fails.append("light place %r reach %r" % (tuple(o.location), o.data.cutoff_distance))
        if o.data.type == 'SPOT' and (o.matrix_world.to_3x3() @ Vector((0, 0, -1)) - Vector((0, 0, -1))).length > 1e-3:
            fails.append("a spot that shines down in the game (+Z) does not")
    mats = [m for m in bpy.data.materials if cw.base_name(m.name) == mat]
    blended = [m for m in mats if getattr(m, "blend_method", "BLEND") == 'BLEND'
               and getattr(m, "surface_render_method", "BLENDED") == 'BLENDED']
    print("DARK_DECAL %d of %d" % (len(blended), len(mats)))
    if not mats or len(blended) != len(mats):
        fails.append("dark decal")
    # Model 102's material is not named, so it stays as imported.
    other = [m for m in bpy.data.materials if cw.base_name(m.name) == "Mat_58247"]
    if any(getattr(m, "surface_render_method", "") == 'BLENDED' for m in other):
        fails.append("dark decal on an unnamed material")

    scene = bpy.context.scene
    env = [n for n in scene.world.node_tree.nodes if n.type == 'TEX_ENVIRONMENT'] if scene.world else []
    sky_img = env[0].image if env else None
    print("SKY %s" % (sky_img.filepath if sky_img else "none"))
    sky_ok = sky_img is not None and env[0].outputs["Color"].is_linked and         os.path.samefile(bpy.path.abspath(sky_img.filepath), os.path.join(scratch, sky_rel))
    if not sky_ok:
        fails.append("sky")
    sun = bpy.data.objects.get("Sun")
    want = Vector(man["light"]["sun"]["blenderDirection"]).normalized()
    got = (sun.matrix_world.to_3x3() @ Vector((0, 0, -1))).normalized() if sun else Vector()
    print("SUN (%.3f,%.3f,%.3f)" % tuple(got))
    if sun is None or sun.data.type != 'SUN' or got.dot(want) < 0.9999:
        fails.append("sun")
    if got.z >= 0:   # blenderDirection is the direction the light travels: down onto the map
        fails.append("sun points up")

    scene.frame_set(scene.render.fps)   # t = 1 s
    maps = [n for m in mats for n in m.node_tree.nodes if n.type == 'MAPPING']
    if not maps:
        fails.append("no mapping node")
    for n in maps:
        loc = n.inputs["Location"].default_value
        print("UV_SCROLL %.4f %.4f" % (loc[0], loc[1]))
        # glTF V is Blender's 1 - V, so V scrolls with the opposite sign.
        if abs(loc[0] - 0.25) > 1e-4 or abs(loc[1] + 0.5) > 1e-4:
            fails.append("scroll at 1 s")
        img = n.outputs["Vector"].links[0].to_node if n.outputs["Vector"].links else None
        if img is None or img.type != 'TEX_IMAGE':
            fails.append("mapping not feeding the image")
    scene.frame_set(0)
    for n in maps:
        if abs(n.inputs["Location"].default_value[0]) > 1e-6:
            fails.append("scroll at 0 s")
    # --no-dark-decal: the same manifest, the material left as imported.
    cw.import_world(scratch, dark_decal=False)
    mats = [m for m in bpy.data.materials if cw.base_name(m.name) == mat]
    if not mats or any(getattr(m, "surface_render_method", "") == 'BLENDED' for m in mats):
        fails.append("--no-dark-decal")
    # Task 15d: models 102 and 103 share one material key. A dark decal on 103's material only
    # splits it into two Blender materials of that key: 102's as imported, 103's blended.
    man["models"][2]["darkDecalMaterials"] = ["Mat_58247"]
    with open(path, "wb") as f:
        f.write(json.dumps(man, indent=2).encode("utf-8"))
    if not cw.import_world(scratch, verify=True):
        fails.append("verify (variant)")
    key = man["models"][1]["materialKeys"][0]
    of_key = [m for m in bpy.data.materials if m.get(cw.MATERIAL_KEY) == key]
    dark = [m for m in of_key if getattr(m, "surface_render_method", "") == 'BLENDED']
    print("VARIANTS %d dark=%d" % (len(of_key), len(dark)))
    if len(of_key) != 2 or len(dark) != 1:
        fails.append("dark-decal variant of a shared key")
    # One placement swaps its model's colour texture; its neighbours keep the model's own.
    cell = next(c for c in man["cells"] if c.get("instances"))
    inst = cell["instances"][0]
    model = man["models"][inst["model"]]
    key = model["materialKeys"][0]
    own = next(os.path.basename(n.image.filepath) for m in bpy.data.materials if m.get(cw.MATERIAL_KEY) == key
               for n in cw.image_nodes_of(m))
    shutil.copyfile(os.path.join(scratch, "textures", own), os.path.join(scratch, "textures", "999.png"))
    path_m = os.path.join(scratch, model["materials"])
    with open(path_m, "rb") as f:
        doc = json.loads(f.read().decode("utf-8"))
    next(e for e in doc["materials"] if e.get("key") == key)["blit"] = {"propmatb": int(os.path.splitext(own)[0])}
    with open(path_m, "wb") as f:
        f.write(json.dumps(doc).encode("utf-8"))
    inst["blit"] = [998, 999]   # propmata names nothing here
    with open(path, "wb") as f:
        f.write(json.dumps(man, indent=2).encode("utf-8"))
    # From the folder above, by its bare name: Blender does not find an image by such a path.
    was = os.getcwd()
    os.chdir(os.path.dirname(os.path.abspath(scratch)))
    ok = cw.import_world(os.path.basename(os.path.abspath(scratch)), verify=True)
    os.chdir(was)
    if not ok:
        fails.append("verify (texture swap)")
    drawn = {}
    for e in bpy.data.objects:
        if e.instance_type == 'COLLECTION' and "castlemist_prop" in e:
            files = {os.path.basename(n.image.filepath) for o in e.instance_collection.objects if o.type == 'MESH'
                     for s in o.material_slots if s.material for n in cw.image_nodes_of(s.material)}
            drawn[(e["castlemist_cell"], e["castlemist_prop"])] = files
    at = (cell["id"], inst["prop"])
    n = sum("999.png" in f for f in drawn.values())
    print("SWAPPED %d of %d" % (n, len(drawn)))
    if n != 1 or "999.png" not in drawn[at] or own in drawn[at]:
        fails.append("texture swap")
    # A colour file beside a cell's plants: the points carry it, and the named material multiplies by it.
    fol = next(c["foliage"] for c in man["cells"] if c.get("foliage"))
    fol["colors"] = fol["file"][:-4] + ".colors.bin"
    with open(os.path.join(scratch, fol["colors"]), "wb") as f:
        f.write(bytes([128, 128, 128, 0]) * (fol["records"] - 1) + bytes([255, 0, 128, 1]))   # the last plant
    entry = man["foliage"]["models"][-1]
    with open(os.path.join(scratch, man["models"][entry["model"]]["materials"]), "rb") as f:
        entry["tintMaterials"] = [json.loads(f.read().decode("utf-8"))["materials"][0]["name"]]
    with open(path, "wb") as f:
        f.write(json.dumps(man, indent=2).encode("utf-8"))
    if not cw.import_world(scratch, verify=True):
        fails.append("verify (plant colours)")
    tints = [tuple(round(v, 3) for v in x.vector) for o in bpy.data.objects
             if o.type == 'MESH' and cw.PLANT_TINT in o.data.attributes for x in o.data.attributes[cw.PLANT_TINT].data]
    own = [t for t in tints if t != (0.0, 0.0, 0.0)]
    nodes = [m for m in bpy.data.materials if m.use_nodes and any(n.type == 'ATTRIBUTE' and n.attribute_name == cw.PLANT_TINT
                                                                 for n in m.node_tree.nodes)]
    print("PLANT_COLOURS %d %s materials=%d" % (len(own), own[:1], len(nodes)))
    if len(own) != 1 or abs(own[0][0] - (2 ** 2.2 - 1)) > 1e-2 or own[0][1] != -1.0 or len(nodes) != 1:
        fails.append("plant colours")
    # What Blender's glTF import makes of COLOR_0: a multiply into the colour and one into the opacity.
    def mesh_colour(name):
        m = bpy.data.materials.new(name)
        m.use_nodes = True
        nt = m.node_tree
        bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
        img, col = nt.nodes.new('ShaderNodeTexImage'), nt.nodes.new('ShaderNodeVertexColor')
        mix, alpha = nt.nodes.new('ShaderNodeMix'), nt.nodes.new('ShaderNodeMath')
        mix.data_type, mix.blend_type, alpha.operation = 'RGBA', 'MULTIPLY', 'MULTIPLY'
        nt.links.new(img.outputs["Color"], mix.inputs[6])
        nt.links.new(col.outputs["Color"], mix.inputs[7])
        nt.links.new(mix.outputs[2], bsdf.inputs["Base Color"])
        nt.links.new(col.outputs["Alpha"], alpha.inputs[0])
        nt.links.new(img.outputs["Alpha"], alpha.inputs[1])
        nt.links.new(alpha.outputs[0], bsdf.inputs["Alpha"])
        return m

    def ends(m):
        bsdf = next(n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
        return [bsdf.inputs[k].links[0].from_node.type if bsdf.inputs[k].is_linked else None for k in ("Base Color", "Alpha")]

    m, glow, effect = mesh_colour("mesh colour"), mesh_colour("glow"), mesh_colour("effect")
    dropped = cw.drop_vertex_colour(m) and not cw.drop_vertex_colour(m)
    kept = cw.drop_vertex_colour(glow, {"colour"}) and not cw.drop_vertex_colour(effect, {"colour", "opacity"})
    print("MESH_COLOUR %s %s %s %s %s" % (dropped, kept, ends(m), ends(glow), ends(effect)))
    if not dropped or not kept or ends(m) != ['TEX_IMAGE', 'TEX_IMAGE'] or ends(glow) != ['MIX', 'TEX_IMAGE'] or \
            ends(effect) != ['MIX', 'MATH']:
        fails.append("mesh colour")
    # An effect in the export: its shader takes the opacity from the mesh colour (alpha 0.25 here), so the
    # import keeps the multiply. With the facts of a plant's shader the same model loses it.
    model = man["models"][0]
    path_g, path_m = os.path.join(scratch, model["glb"]), os.path.join(scratch, model["materials"])
    with open(path_g, "rb") as f:
        glb = f.read()
    n_json = struct.unpack_from("<I", glb, 12)[0]
    g, blob = json.loads(glb[20:20 + n_json].decode("utf-8")), glb[28 + n_json:]
    for p in [p for me in g["meshes"] for p in me["primitives"]]:
        n = g["accessors"][p["attributes"]["POSITION"]]["count"]
        p["attributes"]["COLOR_0"] = len(g["accessors"])
        g["accessors"].append({"bufferView": len(g["bufferViews"]), "componentType": 5126, "count": n, "type": "VEC4"})
        g["bufferViews"].append({"buffer": 0, "byteOffset": len(blob), "byteLength": 16 * n})
        blob += struct.pack("<4f", 1, 1, 1, 0.25) * n
    for gm in g["materials"]:
        gm["alphaMode"] = "BLEND"
    g["buffers"][0]["byteLength"] = len(blob)
    text = json.dumps(g).encode("utf-8")
    text += b" " * (-len(text) % 4)
    with open(path_g, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 28 + len(text) + len(blob)) + struct.pack("<I4s", len(text), b"JSON") +
                text + struct.pack("<I4s", len(blob), b"BIN\0") + blob)
    with open(path_m, "rb") as f:
        doc = json.loads(f.read().decode("utf-8"))
    doc["shaderFactsFile"] = "../../effect_facts.json"
    for e in doc["materials"]:
        e["shaderFactsRef"] = "effect"
    with open(path_m, "wb") as f:
        f.write(json.dumps(doc).encode("utf-8"))
    got = []
    for feeds in (["emission", "opacity"], ["coord", "fog", "lit"]):
        facts = {"effect": {"inputs": {"vertexColor": {"used": True, "channels": "xyzw", "feeds": feeds}}, "emission": []}}
        with open(os.path.normpath(os.path.join(os.path.dirname(path_m), doc["shaderFactsFile"])), "wb") as f:
            f.write(json.dumps({"facts": facts}).encode("utf-8"))
        cw.import_world(scratch)
        keys = set(model["materialKeys"])
        got.append(sum(n.type == 'VERTEX_COLOR' and n.outputs["Alpha"].is_linked for m in bpy.data.materials
                       if m.get(cw.MATERIAL_KEY) in keys for n in m.node_tree.nodes))
    print("EFFECT_COLOUR %s" % got)
    if got[0] < 1 or got[1]:
        fails.append("mesh colour of an effect")
    # A second colour texture over the first (models[].colorLayers): mixed in the stored numbers, and a
    # placement's colour only on the layer that takes one. A UV set the mesh has not leaves it as it is.
    lay = bpy.data.materials.new("layers")
    lay.use_nodes = True
    bsdf = next(n for n in lay.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
    first = lay.node_tree.nodes.new('ShaderNodeTexImage')
    first.image = bpy.data.images.load(os.path.join(scratch, "textures", "999.png"), check_existing=True)
    first.image.colorspace_settings.name = "sRGB"
    lay.node_tree.links.new(first.outputs["Color"], bsdf.inputs["Base Color"])
    own_id = int(next(f for f in os.listdir(os.path.join(scratch, "textures")) if f[:-4].isdigit() and f != "999.png")[:-4])
    tex = {"texture": own_id, "uv": 1}
    layers = [{"texture": 999, "uv": 0, "weight": [], "multiply": [dict(tex, fade=0.5)], "placementColor": True},
              dict(tex, weight=[dict(tex, channel="a", curve="2x"), dict(tex, channel="r", curve="1-x")], multiply=[],
                   upFall=[0.2, 0.9], placementColor=False)]
    short = cw.add_color_layers(lay, layers, ["UVMap"], scratch)
    done = cw.add_color_layers(lay, layers, ["UVMap", "UVMap.001"], scratch)
    tinted = cw.tint_material(lay, (0.5, 1.0, 2.0), {})
    kinds = [n.type for n in lay.node_tree.nodes]
    spaces = {n.image.colorspace_settings.name for n in cw.base_color_images(lay)}
    tint = [tuple(round(v, 3) for v in n.inputs[1].default_value) for n in tinted.node_tree.nodes if n.label == cw.LAYER_COLOUR]
    print("COLOUR_LAYERS %s %s %s %s %s %s" % (short, done, ends(lay)[0], kinds.count('MIX'), sorted(spaces), tint))
    if short or not done or ends(lay)[0] != 'GAMMA' or ends(tinted)[0] != 'GAMMA' or kinds.count('MIX') != 1 or \
            spaces != {"Non-Color"} or first.image.colorspace_settings.name != "sRGB" or tint != [(0.73, 1.0, 1.37)]:
        fails.append("colour layers")
    # A decal over a step in the floor, under the mirrored root: its one normal stays up through the bake.
    me = bpy.data.meshes.new("step")
    me.from_pydata([(0, 0, 0), (1, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 1), (1, 1, 1), (2, 0, 1), (2, 1, 1)], [],
                   [(0, 1, 3, 2), (1, 4, 5, 3), (4, 6, 7, 5)])
    me.shade_smooth()
    me.normals_split_custom_set_from_vertices([(0, 0, -1)] * 8)
    step = bpy.data.objects.new("Decal_step", me)
    bpy.context.scene.collection.objects.link(step)
    step.matrix_world = Matrix.Diagonal((1, 1, -1, 1))
    bpy.context.view_layer.update()
    cw.bake_meshes([step])
    worst = min(n.vector.z for n in me.corner_normals)
    print("DECAL_NORMAL %.3f" % worst)
    if worst < 0.99:
        fails.append("decal normals")
    # Another placement has a colour of its own: the material it takes it on is doubled for it alone.
    # Its model also has a far stand-in and a part no clip shows: neither is drawn.
    other = next(i for c in man["cells"] for i in c.get("instances") or [] if i["prop"] != inst["prop"])
    model = man["models"][other["model"]]
    key = model["materialKeys"][0]
    name = next(cw.base_name(m.name) for m in bpy.data.materials if m.get(cw.MATERIAL_KEY) == key)
    with open(os.path.join(scratch, model["materials"]), "rb") as f:
        names = {e.get("name") for e in json.loads(f.read().decode("utf-8"))["materials"]}
    model["colorMaterials"] = sorted(n for n in names | {name} if n)
    other["color"] = [0x13, 0x8D, 0xFF, 0x80]
    with open(path, "wb") as f:
        f.write(json.dumps(man, indent=2).encode("utf-8"))
    if not cw.import_world(scratch, verify=True):
        fails.append("verify (placement colour)")
    tinted = {}
    for e in bpy.data.objects:
        if e.instance_type == 'COLLECTION' and "castlemist_prop" in e:
            for o in e.instance_collection.objects:
                for s in o.material_slots if o.type == 'MESH' else ():
                    for n in s.material.node_tree.nodes if s.material and s.material.use_nodes else ():
                        if n.label == "Placement colour":
                            tinted[e["castlemist_prop"]] = [round(v, 3) for v in n.inputs[1].default_value]
    print("TINTED %s" % tinted)
    if list(tinted) != [other["prop"]] or tinted[other["prop"]] != [round((c / 255 * 2) ** 2.2, 3) for c in (0xFF, 0x8D, 0x13)]:
        fails.append("placement colour")
    entry = bpy.data.collections.new("t")
    ob = bpy.data.objects.new("lod_1", bpy.data.meshes.new("m"))
    near = bpy.data.objects.new("rock", bpy.data.meshes.new("m"))
    bpy.context.scene.collection.children.link(entry)
    entry.objects.link(ob)
    entry.objects.link(near)
    if cw.hide_stand_ins(entry, {"lod_1"}, bpy.context.scene.collection) != 1 or [o.name for o in entry.objects] != ["rock"]:
        fails.append("far stand-in")
    cw.show_parts([near], ["rock"])
    if not near.hide_render:
        fails.append("hidden part")
    # A skinned model under a mirrored, uneven root: a step with one hard edge, normals far from its faces, a shape
    # key and UVs. Each corner's normal, the shape and the UVs come through the bake, at rest and posed.
    me = bpy.data.meshes.new("model")
    me.from_pydata([(0, 0, 0), (1, 0, 0), (0, 1, 0), (1, 1, 0), (1, 0, 1), (1, 1, 1), (2, 0, 1), (2, 1, 1)], [],
                   [(0, 1, 3, 2), (1, 4, 5, 3), (4, 6, 7, 5)])
    me.shade_smooth()
    uv = me.uv_layers.new(name="UVMap")
    for loop in me.loops:
        uv.data[loop.index].uv = (0.3 * loop.vertex_index, 0.1 * loop.vertex_index ** 2)
    for edge in me.edges:
        edge.use_edge_sharp = set(edge.vertices) == {1, 3}   # the first face stands apart from the other two
    leaning = [Vector(n).normalized() for n in ((0.7, 0.2, 0.6), (-0.3, 0.8, 0.5))]
    me.normals_split_custom_set([leaning[loop.index >= 4] for loop in me.loops])
    ob = bpy.data.objects.new("Model", me)
    ob.shape_key_add(name="Basis")
    ob.shape_key_add(name="Up").data[0].co = (0, 0, 2)
    ob.vertex_groups.new(name="bone").add(range(8), 1.0, 'REPLACE')
    arm = bpy.data.objects.new("Rig", bpy.data.armatures.new("Rig"))
    top = bpy.data.objects.new("GW2_MapToGltf", None)
    for o in (ob, arm, top):
        bpy.context.scene.collection.objects.link(o)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode='EDIT')
    arm.data.edit_bones.new("bone").tail = (0, 1, 0)
    bpy.ops.object.mode_set(mode='OBJECT')
    ob.parent, arm.parent = arm, top
    ob.modifiers.new("Armature", 'ARMATURE').object = arm
    ob.matrix_local = Matrix.Rotation(0.5, 4, 'X') @ Matrix.Diagonal((1, 2, 0.5, 1))
    top.matrix_world = Matrix.Diagonal((3, 3, -3, 1))

    def corners(posed):
        """(face, vertex) -> the corner's world normal, its UV and the shape key's place of its vertex."""
        arm.pose.bones["bone"].rotation_mode = 'QUATERNION'
        arm.data.pose_position = 'POSE' if posed else 'REST'
        bpy.context.view_layer.update()
        o = ob.evaluated_get(bpy.context.evaluated_depsgraph_get())
        turn = o.matrix_world.to_3x3().inverted().transposed()
        return {(f.index, o.data.loops[i].vertex_index): (
            (turn @ o.data.corner_normals[i].vector).normalized(), o.data.uv_layers[0].data[i].uv.copy(),
            ob.matrix_world @ ob.data.shape_keys.key_blocks["Up"].data[o.data.loops[i].vertex_index].co)
            for f in o.data.polygons for i in f.loop_indices}

    arm.pose.bones["bone"].rotation_quaternion = (0.8, 0.0, 0.6, 0.0)
    bpy.context.view_layer.update()
    faces = [(ob.matrix_world.to_3x3().inverted().transposed() @ f.normal).normalized() for f in me.polygons]
    before = [corners(posed) for posed in (False, True)]
    # Posed, a normal turns with the bone: what Blender shows before the bake is off, under an uneven scale.
    bone = arm.pose.bones["bone"]
    turn = (arm.matrix_world @ bone.matrix @ bone.bone.matrix_local.inverted() @ arm.matrix_world.inverted()).to_3x3()
    before[1] = {k: (turn @ before[0][k][0], *c[1:]) for k, c in before[1].items()}
    cw.bake_objects([ob, arm, top], [])
    after = [corners(posed) for posed in (False, True)]
    far = [max(math.degrees(b[k][0].angle(a[k][0])) for k in b) for b, a in zip(before, after)]
    print("MODEL_NORMAL %.2f %.2f" % tuple(far))
    if max(far) > 0.5:
        fails.append("model normals")
    if any((b[k][i] - a[k][i]).length > 1e-4 for b, a in zip(before, after) for k in b for i in (1, 2)):
        fails.append("model UVs or shape")
    if ob.matrix_world.determinant() < 0 or any(
            f.normal.dot(want) < 0.99 for f, want in zip(ob.data.polygons, faces)):
        fails.append("model faces")
    print("EXTRAS OK" if not fails else "EXTRAS FAIL " + ", ".join(fails))


main()
