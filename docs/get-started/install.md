# Install

## What you need

- Windows 10 or 11, 64-bit.
- A graphics card with Direct3D 11.
- Guild Wars 2, installed. Castlemist reads its `Gw2.dat`.

Optional:

| Extra | For | Read |
| --- | --- | --- |
| A GW2 API key | the Character Ripper | [API keys](../using/tools/api-keys.md) |
| Blender 4.x | `.fbx` files for VRChat and Unity | [Install Blender](../blender/install.md) |
| Unity 2022.3.22f1 | importing maps and avatars | [Unity & VRChat](../unity/README.md) |

## Download

1. Go to the [Releases page](https://github.com/spjinx/castlemist/releases).
2. Download the newest `castlemist-<version>-windows-x64.zip`.
3. Unzip it into a folder you can write to, like `C:\castlemist` or your
   Documents. Not `Program Files`: Castlemist saves its files beside the exe.
4. Run `castlemist.exe`.

There is no installer. To remove Castlemist, delete the folder.

## Update

Close Castlemist and unzip the new version over the old folder. Your looks,
lists and other files stay. If you use a new folder, copy
[your own files](files.md#yours-keep-these) into it.

## What is in the zip

| File or folder | What it is |
| --- | --- |
| `castlemist.exe` | the app |
| `gw2dat_cli.exe`, `gw2index.exe` | the [command-line tools](../cli/index.md) |
| `tools\blender` | the [Blender scripts](../blender/scripts.md) |
| `tools\unity` | the [Unity package](../unity/setup.md) (from 0.6) |
| `dumps\` | an empty folder for the files setup makes |

Nothing from the game is in the zip.

**Next:** [First run](first-run.md)
