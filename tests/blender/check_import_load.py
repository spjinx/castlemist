"""Headless check that castlemist_world.py --import does not slow down as a map fills up: Blender works through
all that the current scene shows at each import and each operator, so every file must be loaded into a scene
that shows nothing yet.

    blender -b --factory-startup -P tests/blender/check_import_load.py -- \
        <tools/blender/castlemist_world.py> <fixture dir> <scratch dir>

<scratch dir> is replaced by a copy of the fixture with two prop sounds. Prints SHOWN <objects the scene shows
at each model and cell> and SPEAKERS <objects it shows at each speaker>, then LOAD OK, or LOAD FAIL <why>.
"""
import importlib.util
import json
import os
import shutil
import sys
import wave

import bpy


def main():
    script, fixture, scratch = sys.argv[sys.argv.index("--") + 1:]
    spec = importlib.util.spec_from_file_location("castlemist_world", script)
    cw = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(cw)
    shutil.rmtree(scratch, ignore_errors=True)
    shutil.copytree(fixture, scratch, ignore=shutil.ignore_patterns("*.fbx", "blender.log"))
    os.makedirs(os.path.join(scratch, "audio"))
    with wave.open(os.path.join(scratch, "audio", "s.wav"), "wb") as w:
        w.setparams((1, 2, 22050, 0, "NONE", ""))
        w.writeframes(b"\0\0" * 22050)
    sound = {"index": 0, "mode": "loop", "files": [{"path": "audio/s.wav"}]}
    with open(os.path.join(scratch, "audio", "map_sounds.json"), "w") as f:
        json.dump({"scripts": {"7": {"sounds": [sound]}},
                   "emitters": [{"script": 7, "play": [0], "map": [k, 0, 0], "prop": k} for k in (1, 2)]}, f)

    fails, shown, at_speaker, leftovers = [], [], [], []
    from io_scene_gltf2.blender.imp import mesh as importer
    own_bpy = importer.bpy
    own_gltf, own_move = cw.import_gltf, cw.move_to

    def import_gltf(path):
        if not path.endswith("probe.glb"):   # one file, loaded once into the full scene
            shown.append(len(bpy.context.view_layer.objects))
        own_gltf(path)
        leftovers.extend(o.name for o in bpy.data.objects if o.name.startswith("##"))

    def move_to(o, col):
        if o.type == 'SPEAKER':
            at_speaker.append(len(bpy.context.view_layer.objects))
        own_move(o, col)

    cw.import_gltf, cw.move_to = import_gltf, move_to
    if not cw.import_world(scratch, verify=True):
        fails.append("verify")
    print("SHOWN", *shown)
    print("SPEAKERS", *at_speaker)
    if len(shown) != 4 or any(shown):
        fails.append("a file was loaded into a scene that shows objects")
    if at_speaker != [1, 1]:
        fails.append("a speaker was made in a scene that shows other objects")
    if leftovers or importer.bpy is not own_bpy:
        fails.append("the glTF importer's helpers: %s" % leftovers)
    speakers = [o for o in bpy.context.scene.objects if o.type == 'SPEAKER']
    if [len(o.animation_data.nla_tracks) for o in speakers] != [1, 1]:
        fails.append("speakers without their sound strip")
    selected = [o.name for o in bpy.context.scene.objects if o.select_get()]   # the hidden ones too
    if selected != [speakers[-1].name]:
        fails.append("selected: %s" % selected)

    def clean(when):
        if [s.name for s in bpy.data.scenes] != ["Scene"] or bpy.context.scene.name != "Scene":
            fails.append("%s: scenes %s, in %s" % (when, [s.name for s in bpy.data.scenes], bpy.context.scene.name))
        if "glTF_not_exported" in bpy.data.collections:
            fails.append("%s: the bone shapes' collection stays" % when)

    clean("after an import")

    def broken(*_args):
        raise RuntimeError("broken on purpose")

    cw.read_swappable = broken   # after the first model is in
    try:
        cw.import_world(scratch)
        fails.append("the error did not come through")
    except RuntimeError as e:
        if str(e) != "broken on purpose":
            fails.append(str(e))
    clean("after an error")
    print("LOAD OK" if not fails else "LOAD FAIL " + "; ".join(fails))
    sys.exit(1 if fails else 0)


main()
