"""Check packed GLB images and broken paths in the FBX folder converter."""
import importlib.util
from pathlib import Path
import sys
import tempfile

import bpy
from io_scene_fbx import encode_bin


def check_links(converter, root):
    fbx = root / "sample.fbx"
    texture = root / "swatch.png"
    tree = encode_bin.FBXElem(b"")
    objects = encode_bin.FBXElem(b"Objects")
    video = encode_bin.FBXElem(b"Video")
    link = encode_bin.FBXElem(b"RelativeFilename")
    link.add_string(b"swatch.png")
    tree.elems.append(objects)
    objects.elems.append(video)
    video.elems.append(link)
    encode_bin.write(str(fbx), tree, 7400)

    def rejects_link():
        try:
            converter.validate_fbx_image_links(str(fbx))
        except ValueError as e:
            assert "swatch.png" in str(e), e
        else:
            raise AssertionError("accepted a broken FBX image link")

    rejects_link()
    texture.mkdir()
    rejects_link()
    texture.rmdir()
    texture.touch()
    assert converter.validate_fbx_image_links(str(fbx)) == 1


def check_packed_glb(converter, root):
    converter.empty_scene()
    bpy.ops.mesh.primitive_plane_add()
    material = bpy.data.materials.new("Paint")
    material.use_nodes = True
    bpy.context.object.data.materials.append(material)
    image = bpy.data.images.new("Paint color", width=2, height=2)
    image.pack()
    node = material.node_tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    shader = next(n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    material.node_tree.links.new(node.outputs["Color"], shader.inputs["Base Color"])
    src = root / "packed.glb"
    dst = root / "packed.fbx"
    bpy.ops.export_scene.gltf(filepath=str(src), export_format="GLB")
    converter.glb_to_fbx(str(src), str(dst))
    assert converter.validate_fbx_image_links(str(dst)) == 1
    paths = list((root / "FBX_Images").iterdir())
    assert len(paths) == 1
    paths[0].unlink()
    assert converter.to_fbx(str(root))  # a newer FBX with a broken link is rebuilt
    assert converter.validate_fbx_image_links(str(dst)) == 1


if __name__ == "__main__":
    spec = importlib.util.spec_from_file_location("converter", sys.argv[-1])
    converter = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(converter)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        check_packed_glb(converter, root)
        check_links(converter, root)
    print("FBX links OK")
