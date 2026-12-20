# Fit GW2 gear to your avatar

Three advanced scripts put GW2 armor and weapons on **your own** avatar,
instead of using the GW2 body. They run in Blender from the command line.

!!! warning "Advanced"
    These scripts are for people who know Blender and Unity avatars. Results
    depend on your avatar. Check every piece.

Each script starts with the same line:

```
blender -b --factory-startup --python <script> -- <options>
```

## castlemist_bodyfit.py: armor on your body

Fits each GW2 armor piece onto your avatar's body, as its own piece.

**You need:** your avatar `.fbx`, and a parts folder from:

```
gw2dat_cli character-assemble --manifest me.json --dat <Gw2.dat> --out <parts folder> --metres --weapons none
```

**Run:**

```
blender -b --factory-startup --python castlemist_bodyfit.py -- --avatar <your.fbx> --parts <parts folder> --out <out folder>
```

**You get:**

- `<avatar>_body.fbx`: your body, with a `GW2Discard` UV map that hides skin
  under armor (Poiyomi UV Tile Discard).
- `pieces\*.fbx`: one per armor piece, weighted to your rig.
- `Textures\`, `materials.json`, `outfit.json`.

Then in Unity: **Castlemist > Avatar > Wear GW2 Outfit (selected avatar + outfit.json)**.

## castlemist_bodyprofile.py: GW2 character in your shape

Reshapes a GW2 character to your avatar's proportions. It keeps GW2's
skeleton, face shapes and animations.

**You need:** a `gw2dat_cli character-vrchat` export (its `.glb`) and your
avatar `.fbx`.

```
blender -b --factory-startup --python castlemist_bodyprofile.py -- --model <character .glb> --avatar <your.fbx> --out <out folder>
```

You get a body `.fbx`, one `.fbx` per piece, `outfit.json` and a `.blend`.

Texture baking from your avatar (`--bake`) is UNPROVEN on layered meshes.

## castlemist_weaponfit.py: weapons on your rig

Puts GW2 weapons on your avatar's holsters and hands. A weapon keeps one size
and side wherever it goes.

**You need:** parts from `gw2dat_cli character-assemble --weapons stowed`
(and `--weapons hands`).

```
blender -b --factory-startup --python castlemist_weaponfit.py -- <your.fbx> <your body object> <body.glb> <out.fbx> <out.blend> "Axe Hip=<axe.glb>"
```

Name each weapon `<Kind> <Place>`, like `Greatsword Back` or `Torch Hand`.
Add `@mirror` for an off-hand weapon.

Then in Unity: **Castlemist > Avatar > Rebuild GW2 Weapons from Set FBX (merged avatar + weapon set fbx)**.

**See also:** [Unity: avatars](../unity/avatars.md),
[Poiyomi](../compatibility/poiyomi.md),
[Command line: characters](../cli/characters.md).
