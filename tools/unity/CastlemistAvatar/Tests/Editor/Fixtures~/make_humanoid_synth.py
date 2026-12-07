# castlemist avatar import tests (G2-T3, R14-F05): writes humanoid_synth.fbx, the synthetic avatar
# the Unity EditMode tests import. Run headless (no GUI):
#   blender -b --factory-startup -P make_humanoid_synth.py -- humanoid_synth.fbx
# The rig is a T-posed humanoid, metres, Z up, facing -Y, exported with castlemist_vrchat.py's
# FBX options. Besides the humanoid bones (named as character-vrchat names them; the jaw is
# "JawBone") it has unmapped transforms: "Armature" and "root" between the model root and the
# hips, "HipsHelper" under the hips, the face bone "MouthTop", and the mesh "Body" beside the
# armature. One action, "Talk", opens and closes the jaw and moves MouthTop.
import math
import sys

import bpy

out = sys.argv[sys.argv.index("--") + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)

arm_data = bpy.data.armatures.new("Armature")
arm = bpy.data.objects.new("Armature", arm_data)
bpy.context.scene.collection.objects.link(arm)
bpy.context.view_layer.objects.active = arm
bpy.ops.object.mode_set(mode='EDIT')

def bone(name, parent, head, tail):
    b = arm_data.edit_bones.new(name)
    b.head, b.tail = head, tail
    if parent:
        b.parent = arm_data.edit_bones[parent]
    return b

bone("root", None, (0, 0, 0), (0, 0, 0.1))
bone("Hips", "root", (0, 0, 1.0), (0, 0, 1.1))
bone("HipsHelper", "Hips", (0, 0.1, 1.0), (0, 0.15, 1.0))
bone("Spine", "Hips", (0, 0, 1.1), (0, 0, 1.25))
bone("Chest", "Spine", (0, 0, 1.25), (0, 0, 1.42))
bone("Neck", "Chest", (0, 0, 1.5), (0, 0, 1.58))
bone("Head", "Neck", (0, 0, 1.58), (0, 0, 1.78))
bone("JawBone", "Head", (0, -0.03, 1.62), (0, -0.1, 1.58))
bone("MouthTop", "Head", (0, -0.1, 1.64), (0, -0.12, 1.64))
for side, x in (("Left", 1.0), ("Right", -1.0)):
    bone(side + "Shoulder", "Chest", (0.03 * x, 0, 1.44), (0.17 * x, 0, 1.44))
    bone(side + "UpperArm", side + "Shoulder", (0.17 * x, 0, 1.44), (0.45 * x, 0, 1.44))
    bone(side + "LowerArm", side + "UpperArm", (0.45 * x, 0, 1.44), (0.7 * x, 0, 1.44))
    bone(side + "Hand", side + "LowerArm", (0.7 * x, 0, 1.44), (0.8 * x, 0, 1.44))
    bone(side + "UpperLeg", "Hips", (0.1 * x, 0, 0.95), (0.1 * x, 0, 0.52))
    bone(side + "LowerLeg", side + "UpperLeg", (0.1 * x, 0, 0.52), (0.1 * x, 0, 0.08))
    bone(side + "Foot", side + "LowerLeg", (0.1 * x, 0, 0.08), (0.1 * x, -0.12, 0.02))
    bone(side + "Toes", side + "Foot", (0.1 * x, -0.12, 0.02), (0.1 * x, -0.2, 0.02))
bpy.ops.object.mode_set(mode='OBJECT')

# A one-triangle mesh beside the armature (two roots, so the importer keeps "Armature").
mesh = bpy.data.meshes.new("Body")
mesh.from_pydata([(0, 0, 1.0), (0.1, 0, 1.2), (-0.1, 0, 1.2)], [], [(0, 1, 2)])
body = bpy.data.objects.new("Body", mesh)
bpy.context.scene.collection.objects.link(body)

# "Talk": the jaw opens 20 degrees at frame 10 and closes at 20; MouthTop lifts 5 mm.
act = bpy.data.actions.new("Talk")
arm.animation_data_create()
arm.animation_data.action = act
scene = bpy.context.scene
scene.frame_start, scene.frame_end = 1, 20
for f, jaw, lip in ((1, 0.0, 0.0), (10, 20.0, 0.005), (20, 0.0, 0.0)):
    pb = arm.pose.bones["JawBone"]
    pb.rotation_mode = 'XYZ'
    pb.rotation_euler = (math.radians(jaw), 0, 0)
    pb.keyframe_insert("rotation_euler", frame=f)
    mt = arm.pose.bones["MouthTop"]
    mt.location = (0, lip, 0)
    mt.keyframe_insert("location", frame=f)

bpy.ops.export_scene.fbx(
    filepath=out,
    use_selection=False,
    object_types={'ARMATURE', 'MESH'},
    apply_scale_options='FBX_SCALE_ALL',
    apply_unit_scale=True,
    axis_forward='-Z',
    axis_up='Y',
    bake_space_transform=True,
    add_leaf_bones=False,
    primary_bone_axis='Y',
    secondary_bone_axis='X',
    use_armature_deform_only=False,
    bake_anim=True,
    bake_anim_use_all_actions=True,
    bake_anim_use_nla_strips=False,
    bake_anim_force_startend_keying=True,
    bake_anim_simplify_factor=0.0,
)
print("CASTLEMIST wrote", out)
