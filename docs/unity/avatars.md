# Avatars

Turn your GW2 character into a Unity humanoid with GW2's own moves. Steps
4 to 6 are **VRChat only** and need the VRChat Avatars SDK.

Before you start, [set up your project](setup.md), with CastlemistAvatar
added too. **Castlemist > Start Here** (step 3, Avatar) has
the buttons for steps 2 to 4, in order.

## 1. Export your character

**Model only:** in Castlemist, open **Tools > Character Ripper (GW2 API)...**,
pick your character, and click **Export for VRChat...**. You can do step 2.
Step 3 and later need GW2's moves.

**With GW2's moves:** use the command line. Open PowerShell in your Castlemist
folder:

```
.\gw2dat_cli.exe character --key-name main --character "Your Name" --dat "C:\Games\Guild Wars 2\Gw2.dat" --out me.json
.\gw2dat_cli.exe character-vrchat --manifest me.json --dat "C:\Games\Guild Wars 2\Gw2.dat" --out avatar --animator --stance u,w,g
```

Change these to yours:

- `main`: the name you saved your API key under in the Character Ripper.
- `Your Name`: your character's name.
- The `Gw2.dat` path.
- `u,w,g`: the stances. This one means unarmed, one-handed and greatsword.

You get a folder with the `.fbx`, a `.avatar.json` file and a
`<name> - VRChat setup.txt` note.

## 2. Make it a humanoid

1. Copy the folder into `Assets`.
2. Click the `.fbx` in the Project window.
3. Click **Castlemist > Avatar > Import Humanoid from Manifest (selected avatar .fbx)**.
4. Check it: in the **Rig** tab, click **Configure...**. Every bone should be
   green. If something failed, the Console says which bone.

Model-only exports stop here.

## 3. Add GW2's moves

1. Keep the `.fbx` selected.
2. Click **Castlemist > Avatar > Build GW2 Locomotion (selected avatar .fbx)**.

This makes a `<name> GW2 Animator` folder with the controller
`<name> GW2 Locomotion`. Without VRChat, put it on your model's **Animator**.
See [Animation](animation.md) for what is inside.

## 4. Set it up for VRChat (VRChat only)

1. Drag the model into the scene. Add a **VRC Avatar Descriptor**. Fill it in
   from parts 3 and 4 of the `<name> - VRChat setup.txt` note: the descriptor,
   and which bones get PhysBones. Skip its part 1. Step 2 above already did
   the rig.
2. Select the `.fbx`. Click **Castlemist > Avatar > Make GW2 Parameters and Menu (selected avatar .fbx)**.
3. Select the avatar in the scene, and Ctrl-click the `.fbx` in the Project
   window. Click **Castlemist > Avatar > Add GW2 to Selected Avatar**.

## 5. Extras (VRChat only)

- **Glider:** select the avatar, then **Castlemist > Avatar > Add GW2 Glider to Selected Avatar**.
  Needs [VRCFury](../compatibility/vrcfury.md).
- **Weapons:** **Merge GW2 Weapons (selected avatar)** turns the weapons into
  menu toggles. Needs [VRCFury](../compatibility/vrcfury.md).
- **Face:** **Retarget GW2 Face** is only for avatars whose face rig you
  changed after export.

## 6. Get ready to upload (VRChat only)

1. Select the avatar. Click **Castlemist > Avatar > Compress Selected Avatar for Upload**.
   It shrinks the textures and sounds.
2. Open the VRChat SDK's **Builder** tab. It shows the size and any limit you
   are over.
3. Build and test.
