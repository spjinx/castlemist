"""Minimal glTF 2.0 binary writer for the GW1 converter (castlemist's world-export frame:
vertex data in map space, under a GW2_MapToGltf root node)."""
import json
import struct

import numpy as np

# map (x east, y north, z down) -> glTF (x, -z, -y): castlemist's map_to_gltf_root, a reflection.
GLTF_ROOT = [1.0, 0.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0]
FLOAT, UINT32 = 5126, 5125
TYPES = {1: "SCALAR", 2: "VEC2", 3: "VEC3", 4: "VEC4"}


class Glb:
    def __init__(self, generator="castlemist tools/gw1/gwmb_to_world.py"):
        self.j = {"asset": {"version": "2.0", "generator": generator}, "scene": 0, "scenes": [{"nodes": []}],
                  "nodes": [], "meshes": [], "materials": [], "accessors": [], "bufferViews": [], "buffers": []}
        self.bin = bytearray()
        self._images = {}

    def _view(self, data, target):
        while len(self.bin) % 4:
            self.bin.append(0)
        off = len(self.bin)
        self.bin += data
        v = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target:
            v["target"] = target
        self.j["bufferViews"].append(v)
        return len(self.j["bufferViews"]) - 1

    def accessor_u16(self, arr):
        a = np.ascontiguousarray(arr, dtype=np.uint16)
        view = self._view(a.tobytes(), 34962)
        self.j["accessors"].append({"bufferView": view, "componentType": 5123, "count": int(a.shape[0]),
                                    "type": TYPES[a.shape[1]]})
        return len(self.j["accessors"]) - 1

    def accessor(self, arr, indices=False, minmax=False, mat4=False):
        if indices:
            a = np.ascontiguousarray(arr, dtype=np.uint32).reshape(-1)
            view = self._view(a.tobytes(), 34963)
            acc = {"bufferView": view, "componentType": UINT32, "count": int(a.size), "type": "SCALAR"}
        else:
            a = np.ascontiguousarray(arr, dtype=np.float32)
            if a.ndim == 1:
                a = a[:, None]
            view = self._view(a.tobytes(), None if (mat4 or a.shape[0] and a.ndim == 2 and a.shape[1] == 1) else 34962)
            acc = {"bufferView": view, "componentType": FLOAT, "count": int(a.shape[0]),
                   "type": "MAT4" if mat4 else TYPES[a.shape[1]]}
            if minmax:
                acc["min"] = [float(x) for x in a.min(axis=0)]
                acc["max"] = [float(x) for x in a.max(axis=0)]
        self.j["accessors"].append(acc)
        return len(self.j["accessors"]) - 1

    def texture(self, uri):
        if uri in self._images:
            return self._images[uri]
        j = self.j
        j.setdefault("images", []).append({"uri": uri, "mimeType": "image/png", "name": uri.rsplit("/", 1)[-1][:-4]})
        j.setdefault("samplers", [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}])
        j.setdefault("textures", []).append({"source": len(j["images"]) - 1, "sampler": 0})
        self._images[uri] = len(j["textures"]) - 1
        return self._images[uri]

    def material(self, m):
        self.j["materials"].append(m)
        return len(self.j["materials"]) - 1

    def mesh(self, name, attrs, indices, material):
        prim = {"attributes": attrs, "indices": indices}
        if material is not None:
            prim["material"] = material
        self.j["meshes"].append({"name": name, "primitives": [prim]})
        return len(self.j["meshes"]) - 1

    def node(self, n):
        self.j["nodes"].append(n)
        return len(self.j["nodes"]) - 1

    def finish_root(self, children, extra_parent=None):
        """Adds GW2_MapToGltf over `children` (or over one extra parent node holding them) as the scene root."""
        if extra_parent is not None:
            extra_parent = dict(extra_parent, children=children)
            children = [self.node(extra_parent)]
        root = self.node({"name": "GW2_MapToGltf", "matrix": GLTF_ROOT, "children": children})
        self.j["scenes"][0]["nodes"] = [root]

    def save(self, path):
        j = self.j
        ext = sorted({e for m in j["materials"] for e in (m.get("extensions") or {})})
        if ext:
            j["extensionsUsed"] = sorted(set(j.get("extensionsUsed", [])) | set(ext))
        for k in ("materials", "meshes"):
            if not j[k]:
                del j[k]
        while len(self.bin) % 4:
            self.bin.append(0)
        j["buffers"] = [{"byteLength": len(self.bin)}]
        js = json.dumps(j, separators=(",", ":")).encode("utf-8")
        while len(js) % 4:
            js += b" "
        total = 12 + 8 + len(js) + 8 + len(self.bin)
        with open(path, "wb") as f:
            f.write(struct.pack("<III", 0x46546C67, 2, total))
            f.write(struct.pack("<II", len(js), 0x4E4F534A))
            f.write(js)
            f.write(struct.pack("<II", len(self.bin), 0x004E4942))
            f.write(self.bin)
