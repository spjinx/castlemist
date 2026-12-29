"""castlemist_vrchat.py given relative paths (gw2dat_cli character-vrchat --out avatar).

    blender -b --factory-startup -P tests/blender/check_relative_path.py -- <castlemist_vrchat.py> <scratch dir>

Writes a textured triangle as t.glb, runs the script on "t.glb" from its folder and
checks that t.fbx is there. Prints RELATIVE PATH OK.
"""
import json
import os
import runpy
import struct
import sys

import bpy

script, folder = sys.argv[sys.argv.index("--") + 1:][:2]
script = os.path.abspath(script)
os.makedirs(folder, exist_ok=True)
os.chdir(folder)
if os.path.exists("t.fbx"):
    os.remove("t.fbx")

img = bpy.data.images.new("t", 4, 4)
img.file_format = 'PNG'
img.save(filepath=os.path.abspath("t.png"))
with open("t.png", "rb") as f:
    png = f.read()
pos = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
uv = struct.pack("<6f", 0, 0, 1, 0, 0, 1)
blob = pos + uv + png
blob += b"\0" * (-len(blob) % 4)
doc = {
    "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0, "name": "t"}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": 0}]}],
    "materials": [{"name": "m", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
    "textures": [{"source": 0}], "images": [{"bufferView": 2, "mimeType": "image/png"}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
                  {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(pos)},
                    {"buffer": 0, "byteOffset": len(pos), "byteLength": len(uv)},
                    {"buffer": 0, "byteOffset": len(pos) + len(uv), "byteLength": len(png)}],
    "buffers": [{"byteLength": len(blob)}],
}
text = json.dumps(doc).encode()
text += b" " * (-len(text) % 4)
with open("t.glb", "wb") as f:
    f.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(text) + 8 + len(blob)))
    f.write(struct.pack("<I4s", len(text), b"JSON") + text + struct.pack("<I4s", len(blob), b"BIN\0") + blob)

sys.argv = [script, "--", "t.glb", "t.fbx", "--mode", "model", "--no-blend"]
runpy.run_path(script, run_name="__main__")
print("RELATIVE PATH OK" if os.path.isfile("t.fbx") else "FAIL: no t.fbx")
