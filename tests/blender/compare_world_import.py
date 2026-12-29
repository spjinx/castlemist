"""Are two imports of castlemist_world.py the same? For work on the importer's speed.

    blender -b --factory-startup -P compare_world_import.py -- dump <castlemist_world.py> <export dir> <out.jsonl> [<models>]
    blender -b --factory-startup -P compare_world_import.py -- dump-blend <file.blend|file.fbx> <out.jsonl>
    python compare_world_import.py diff <a.jsonl> <b.jsonl>

A dump has one line per datablock: every setting Blender shows of it that is not at its default, its custom
properties, its number of users, and a hash of each big array (a mesh's attributes, corner normals and
weights; an action's keys). <models> keeps the first so many models of the manifest. diff prints the counts per
kind and what differs, then COMPARE SAME or COMPARE DIFFERENT <n>.
"""
import hashlib
import json
import os
import sys

# What a run cannot repeat, or what only leads to other datablocks' own lines.
SKIP = {"rna_type", "session_uid", "original", "id_data", "is_evaluated", "bl_rna", "depsgraph", "preview", "library_weak_reference",
        "is_runtime_data", "asset_data", "bindcode", "users", "matrix_local", "matrix_basis", "animation_visualization", "keying_sets_all",
        "bl_options", "bl_system_properties", "packed_files", "children_recursive"}
MESH_ARRAYS = {"vertices", "edges", "loops", "polygons", "loop_triangles", "loop_triangle_polygons", "attributes",
               "color_attributes", "uv_layers", "vertex_colors", "vertex_normals", "polygon_normals", "corner_normals", "skin_vertices",
               "uv_layer_stencil", "uv_layer_clone"}
KINDS = ("scenes", "collections", "objects", "meshes", "materials", "images", "armatures", "actions", "node_groups", "lights",
         "speakers", "sounds", "worlds", "cameras", "curves", "textures", "texts")


def digest(array):
    return "%d:%s" % (array.size, hashlib.sha1(array.tobytes()).hexdigest()[:16])


def plain(v):
    if isinstance(v, bytes):
        return "%d bytes:%s" % (len(v), hashlib.sha1(v).hexdigest()[:16])
    if hasattr(v, "to_dict"):
        return v.to_dict()
    if hasattr(v, "to_list"):
        return v.to_list()
    if hasattr(v, "name") and hasattr(v, "bl_rna"):
        return "%s:%s" % (v.bl_rna.identifier, v.name)
    if isinstance(v, (int, float, str, bool)) or v is None:
        return v
    if isinstance(v, (set, frozenset)):
        return sorted(v)
    try:
        return [plain(x) for x in v]
    except TypeError:
        return str(type(v))


def read(s, skip=(), depth=0):
    """{setting: value} of an RNA struct; a datablock it points at by its name."""
    import bpy
    out = {}
    for p in s.bl_rna.properties:
        n = p.identifier
        if n in SKIP or n in skip:
            continue
        try:
            v = getattr(s, n)
        except Exception as e:
            out[n] = "unreadable: " + type(e).__name__
            continue
        if p.type == 'POINTER':
            if v is None:
                continue
            if isinstance(v, bpy.types.ID) and not getattr(v, "is_embedded_data", False):
                out[n] = "%s:%s" % (v.bl_rna.identifier, v.name)
            elif isinstance(v, bpy.types.NodeTree):
                out[n] = tree(v)
            elif depth < 4:
                sub = read(v, ("id_data",), depth + 1)
                if sub:
                    out[n] = sub
        elif p.type == 'COLLECTION':
            items = []
            for x in v:
                if x is None or isinstance(x, bpy.types.ID):
                    items.append(x.name if x is not None else None)
                elif depth < 4:
                    items.append(read(x, (), depth + 1))
            if items:
                out[n] = items
        else:
            v = plain(v)
            default = p.default_array if getattr(p, "is_array", False) else getattr(p, "default", None)
            if v != (plain(default) if default is not None else None):
                out[n] = v
    try:
        own = {k: plain(v) for k, v in s.items()}
    except TypeError:
        own = {}
    if own:
        out["[custom]"] = own
    return out


def tree(t):
    def end(node, sockets, sock):
        return [node.name, [x.identifier for x in sockets].index(sock.identifier)]
    out = read(t, ("nodes", "links", "interface"))
    out["nodes"] = []
    for n in t.nodes:
        own = read(n, ("internal_links", "dimensions", "inputs", "outputs", "parent", "location_absolute"))
        own["(inputs)"] = [[s.identifier, plain(getattr(s, "default_value", None)), s.enabled] for s in n.inputs]
        own["(outputs)"] = [[s.identifier, s.enabled] for s in n.outputs]
        out["nodes"].append(own)
    out["links"] = sorted([end(l.from_node, l.from_node.outputs, l.from_socket), end(l.to_node, l.to_node.inputs, l.to_socket)]
                          for l in t.links)
    return out


def arrays_of_mesh(me):
    import numpy as np
    out = {}
    for a in me.attributes:
        field, kind, n = {"FLOAT": ("value", np.float32, 1), "INT": ("value", np.int32, 1), "INT8": ("value", np.int32, 1),
                          "BOOLEAN": ("value", bool, 1), "FLOAT_VECTOR": ("vector", np.float32, 3),
                          "FLOAT2": ("vector", np.float32, 2), "INT32_2D": ("value", np.int32, 2),
                          "INT16_2D": ("value", np.int32, 2), "QUATERNION": ("value", np.float32, 4),
                          "FLOAT_COLOR": ("color", np.float32, 4), "BYTE_COLOR": ("color", np.float32, 4)}.get(a.data_type, (None,) * 3)
        if field is None:
            out[a.name] = "%s %s" % (a.data_type, a.domain)
            continue
        v = np.empty(len(a.data) * n, kind)
        a.data.foreach_get(field, v)
        out[a.name] = "%s %s %s" % (a.data_type, a.domain, digest(v))
    for name, items, field, kind, n in (("faces", me.polygons, "loop_start", np.int32, 1), ("smooth", me.polygons, "use_smooth", bool, 1),
                                        ("corners", me.loops, "vertex_index", np.int32, 1),
                                        ("corner normals", me.corner_normals, "vector", np.float32, 3),
                                        ("face normals", me.polygon_normals, "vector", np.float32, 3)):
        v = np.empty(len(items) * n, kind)
        items.foreach_get(field, v)
        out["(%s)" % name] = digest(v)
    weights = [(v.index, g.group, g.weight) for v in me.vertices for g in v.groups]
    if weights:
        out["(weights)"] = digest(np.array(weights, np.float64))
    out["(uv maps)"] = [(u.name, u.active, u.active_render) for u in me.uv_layers]
    out["(colours)"] = [me.color_attributes.active_color_index, me.color_attributes.render_color_index]
    return out


def curves_of_action(act):
    import numpy as np
    out = []
    for layer in act.layers:
        for strip in layer.strips:
            for bag in strip.channelbags:
                for fc in bag.fcurves:
                    v = np.empty(len(fc.keyframe_points) * 2, np.float32)
                    fc.keyframe_points.foreach_get("co", v)
                    out.append([bag.slot.identifier, fc.data_path, fc.array_index, digest(v), [m.type for m in fc.modifiers]])
    return out


def layers(lc):
    return [lc.name, lc.exclude, lc.hide_viewport, [layers(c) for c in lc.children]]


def write_dump(path):
    import bpy
    root = os.path.dirname(path)
    with open(path, "w", encoding="utf-8") as f:
        for kind in KINDS:
            for d in getattr(bpy.data, kind):
                skip = MESH_ARRAYS if kind == "meshes" else {"pixels"} if kind == "images" else \
                    {"fcurves", "layers", "groups"} if kind == "actions" else {"children", "parent"} if kind == "armatures" else {"all_objects"} if kind == "collections" else ()
                out = read(d, skip)
                out["(users)"] = d.users
                if kind == "meshes":
                    out["(arrays)"] = arrays_of_mesh(d)
                elif kind == "actions":
                    out["(curves)"] = curves_of_action(d)
                elif kind == "node_groups":
                    out = tree(d)
                elif kind == "scenes":
                    for vl, own in zip(d.view_layers, out["view_layers"]):
                        own["(tree)"] = layers(vl.layer_collection)
                        own["(selected)"] = sorted(o.name for o in d.objects if o.select_get(view_layer=vl))
                        own["(visible)"] = digest_names(o.name for o in d.objects if o.visible_get(view_layer=vl))
                elif kind == "objects":
                    out["matrix_world"] = [list(r) for r in d.matrix_world]
                f.write(json.dumps([kind, d.name, out], sort_keys=True, default=str) + "\n")
    print("DUMP %s" % path, " ".join("%s=%d" % (k, len(getattr(bpy.data, k))) for k in KINDS if len(getattr(bpy.data, k))))


def digest_names(names):
    names = sorted(names)
    return "%d:%s" % (len(names), hashlib.sha1("\n".join(names).encode("utf-8")).hexdigest()[:16])


def differences(a, b, at=""):
    if type(a) is not type(b):
        return [(at, a, b)]
    if isinstance(a, dict):
        return [d for k in sorted(set(a) | set(b)) for d in
                ([(at + "/" + k, a.get(k), b.get(k))] if (k in a) != (k in b) else differences(a[k], b[k], at + "/" + k))]
    if isinstance(a, list) and len(a) == len(b):
        return [d for i, (x, y) in enumerate(zip(a, b)) for d in differences(x, y, "%s[%d]" % (at, i))]
    return [] if a == b else [(at, a, b)]


def diff(path_a, path_b):
    both = []
    for path in (path_a, path_b):
        with open(path, encoding="utf-8") as f:
            both.append({(k, n): v for k, n, v in map(json.loads, f)})
    a, b = both
    for kind in KINDS:
        na, nb = (sum(1 for k, _n in x if k == kind) for x in both)
        if na or nb:
            print("%-12s %7d %7d%s" % (kind, na, nb, "" if na == nb else "   <- not the same number"))
    n = 0
    for key in list(a) + [k for k in b if k not in a]:
        if key not in a or key not in b:
            found = [("only in the " + ("first" if key in a else "second"), "", "")]
        else:
            found = differences(a[key], b[key])
        if not found:
            continue
        n += 1
        if n <= 30:
            print("%s %s:" % key, "; ".join("%s: %.80r | %.80r" % d for d in found[:4]), "(%d)" % len(found))
    print("COMPARE SAME" if not n else "COMPARE DIFFERENT %d" % n)
    return n == 0


def main():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
    if args[:1] == ["diff"] and len(args) == 3:
        sys.exit(0 if diff(args[1], args[2]) else 1)
    if args[:1] == ["dump"] and len(args) in (4, 5):
        import importlib.util
        import io
        spec = importlib.util.spec_from_file_location("castlemist_world", args[1])
        cw = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cw)
        if len(args) == 5:
            with open(os.path.join(args[2], "manifest.json"), encoding="utf-8") as f:
                man = json.load(f)
            for m in [m for m in man["models"] if m.get("status") == "ok"][int(args[4]):]:
                m["status"] = "left out"   # the others keep their number
            raw = json.dumps(man).encode("utf-8")
            cw.open = lambda p, *a, **k: io.BytesIO(raw) if os.path.basename(p) == "manifest.json" else open(p, *a, **k)
        cw.import_world(args[2])
        write_dump(args[3])
    elif args[:1] == ["dump-blend"] and len(args) == 3:
        import bpy
        if args[1].lower().endswith(".fbx"):
            bpy.ops.wm.read_factory_settings(use_empty=True)
            bpy.ops.import_scene.fbx(filepath=args[1])
        else:
            bpy.ops.wm.open_mainfile(filepath=args[1])
        write_dump(args[2])
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
