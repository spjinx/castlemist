# GW2 shaders

Castlemist brings its own shaders, made to draw GW2 materials the way the game
does. **Import World** uses them by default. Only the upload note under
"Lock before you upload" is **VRChat only**.

## Which shader does what

| Shader | Draws |
| --- | --- |
| `Castlemist/GW2` | almost every material: props, buildings, armor, glows |
| `Castlemist/GW2 Particle` | particle effects |
| `Castlemist/GW2 Water`, `GW2 Terrain`, `GW2 Sky...` and the rest | the parts of a map they are named after. Import World sets them up. |

## Light Volumes

The GW2 shaders use VRC Light Volumes for their light. If you don't have it,
the shaders show errors and materials turn pink. To use them without it, open
**Castlemist > Start Here** and click **Use light probes** in the setup check.
The shaders then use Unity's light probes instead. See
[VRC Light Volumes](../compatibility/light-volumes.md).

## Poiyomi instead

In the **Import World** window, set **Shader** to **Poiyomi**. This needs
Poiyomi Pro or Toon (version 10 or 11) in the project. A few GW2 effects
still use `Castlemist/GW2`. See [Poiyomi](../compatibility/poiyomi.md).

## Lock before you upload

Locking makes a smaller copy of the shader for each material, without the
parts it doesn't use, so it draws faster.

- Click **Castlemist > Lock GW2 Materials (open scene)**.
- **VRChat only:** lock before you upload. VRChat locks Poiyomi materials for
  you, but not the GW2 ones.
- To change a locked material: click **Unlock** in Start Here (it unlocks
  this scene's materials), make your change, then lock again.
- With a tarball install, the locked copies go in
  `Assets/CastlemistGenerated/Locked`.
- Materials that an animation changes are never locked.

## More detail

- `tools/unity/Castlemist/Shaders/README.md`: every shader setting.
- [gw2-material-channels.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-material-channels.md): what each
  texture channel holds.
- [gw2-shader-facts.md](https://github.com/spjinx/castlemist/blob/master/docs/research/gw2-shader-facts.md): how the game's
  shaders work.
- [poiyomi-10-importer.md](https://github.com/spjinx/castlemist/blob/master/docs/research/poiyomi-10-importer.md): how the
  Poiyomi materials are built.
