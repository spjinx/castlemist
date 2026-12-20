"""Export a synthetic MODL using only the template named on the command line."""

import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import test_gw2dat_ids as dat_fixture


def chunk(name, payload):
    return struct.pack("<4sIHH", name, len(payload) + 4, 1, 12) + payload


def triangle():
    # 32-bit offsets are relative to the pointer field. One geometry and one
    # material, so the exporter keeps the mesh.
    geom = struct.pack("<10I", 1, 4, 4, 4, 3, 1, 36, 12, 3, 40)
    geom += struct.pack("<9f3H", 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 2)
    modl = struct.pack("<6I", 1, 4, 1, 4, 4, 0)
    # Three slots: an empty filename, a real entry that is a RIFF instead of
    # a texture, and a fileId that is absent from the archive.
    modl += struct.pack("<5I", 3, 4, 0, 8, 12)
    modl += struct.pack("<8H", 7001 + 255, 256, 0, 0, 9999 + 255, 256, 0, 0)
    return b"PF\x01\x00\x00\x00\x0c\x00MODL" + chunk(b"GEOM", geom) + chunk(b"MODL", modl)


def field(name, kind, **extra):
    return dict(name=name, kind=kind, **extra)


def template():
    types = {
        "Geometry": [field("meshes", "ptr_array_ptr", element={"struct": "Mesh"})],
        "Mesh": [field("geometry", "ptr", target={"struct": "MeshGeometry"})],
        "MeshGeometry": [field("verts", "struct", type="VertexData"),
                         field("indices", "struct", type="IndexData")],
        "VertexData": [field("vertexCount", "dword"), field("mesh", "struct", type="Vertices")],
        "Vertices": [field("fvf", "dword"), field("vertices", "array_ptr")],
        "IndexData": [field("indices", "array_ptr")],
        "Model": [field("permutations", "array_ptr", element={"struct": "Permutation"})],
        "Permutation": [field("materials", "ptr_array_ptr", element={"struct": "Material"})],
        "Material": [field("materialId", "dword"),
                     field("textures", "array_ptr", element={"struct": "Texture"})],
        "Texture": [field("filename", "filename")],
    }
    return {"chunks": {"GEOM": {"1": "Geometry"}, "MODL": {"1": "Model"}},
            "types": {name: {"fields": fields} for name, fields in types.items()}}


def check(cli, root):
    # Place the executable in the temp dir so it cannot find a template beside
    # the built tool or in the source checkout.
    exe = root / cli.name
    shutil.copy2(cli, exe)
    env = dict(os.environ, PATH=str(cli.parent) + os.pathsep + os.environ["PATH"])
    dat = root / "test.dat"
    dat_fixture.ROW_PAYLOADS[2] = triangle()  # fileId 7004
    dat_fixture.build_dat(dat)
    tpl = root / "explicit.json"
    tpl.write_text(json.dumps(template()), encoding="ascii")

    def run(cmd, *args):
        proc = subprocess.run([str(exe), cmd, "--dat", str(dat), "--template", str(tpl), *args],
                              cwd=root, env=env, capture_output=True, text=True, timeout=30)
        return proc.returncode, json.loads(proc.stdout)

    code, report = run("model", "--file-id", "7004", "--glb", "triangle.glb",
                       "--vrchat", "vrc", "--blender", "-")
    assert code == 0 and report["ok"] and report["totalTriangles"] == 1, report
    assert (root / "triangle.glb").read_bytes().startswith(b"glTF")
    doc = json.loads((root / "vrc" / "model_7004" / "materials.json").read_text())
    for result in (report, report["vrchat"], doc):
        assert result["missingTextureCount"] == 3, result
        issues = result["missingTextures"]
        assert {x["fileId"]: x["reason"] for x in issues} == {
            None: "no_source", 7001: "decode_failed", 9999: "not_in_dat"}, issues
        assert all(x["modelFileId"] == 7004 and x["materialIndex"] == 0 and x["role"] for x in issues)
    log = (root / "triangle_export.log").read_text()
    assert "3 textures missing" in log and "not in your Gw2.dat" in log, log

    code, report = run("model", "--file-id", "7004", "--glb", "vrc")
    assert code != 0 and not report["ok"] and report["glb"]["error"], report

    code, report = run("model-export", "--file-id", "7004", "--out-dir", "world-model")
    assert code == 0 and report["ok"], report
    assert (root / "world-model" / "7004.glb").is_file()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="cm-model-") as temp:
        check(Path(sys.argv[1]).resolve(), Path(temp))
    print("OK model template")
