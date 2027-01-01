/// @file
/// @brief Typed access to the `GW2_*` environment variables used as debug hooks.
/// @ingroup core

#pragma once

#include <cstdint>
#include <string>

namespace castlemist::core {

/// @addtogroup core
/// @{

/// @brief Debug/automation hooks, all read from the environment.
///
/// castlemist has no scripting layer, so headless verification runs are driven
/// by environment variables: set one, launch the exe, read the dump it writes.
/// They are grouped here so that `docs/testing.md` and the code cannot drift.
///
/// | Variable | Effect |
/// |----------|--------|
/// | `GW2_AUTOLOAD=<mftIdx>`  | select that entry at startup and screenshot it |
/// | `GW2_GAMESHOT=1`         | with AUTOLOAD, also screenshot the "Game 1:1" view |
/// | `GW2_DYES=id/mat,...`    | with AUTOLOAD, re-dye armor channels in place, screenshot |
/// | `GW2_SCENE=<baseId>`     | load a map/scene instead of a single model |
/// | `GW2_MAPWIN=<fileId>`    | open the Map window on that map; when every model is in (max 600 s), save a 1280x720 shot, log `mapwin.txt`, quit |
/// | `GW2_MAPWIN_SHOT=<bmp>`  | with MAPWIN, where the shot goes (default `shot_mapwin.bmp` in the dump dir) |
/// | `GW2_MAPWIN_SHADING=geometry` | with MAPWIN, shade in the sub-project 2 look (default: materials) |
/// | `GW2_MAPWIN_TIME=<s>`    | with MAPWIN, freeze the material clock at that time (0 is honoured) |
/// | `GW2_MAPWIN_FOCUS=animated` | with MAPWIN, frame the nearest playing animated placement instead of the whole map |
/// | `GW2_MAPWIN_FOCUS=animatedclear` | with MAPWIN, the same placement from the same distance, 15 degrees down from a heading with a clear sight line |
/// | `GW2_MAPWIN_FOLIAGE=off\|colliders\|all` | with MAPWIN, the Foliage layer off, or on with that sub-mode (default: all with shader and ingame, else colliders; the saved MapWindowFoliage preference is not read) |
/// | `GW2_MAPWIN_FOG=on\|off` | with MAPWIN, the Fog toggle (default: on; the saved MapWindowFog preference is not read or written) |
/// | `GW2_MAPWIN_FILTER=on\|off` | with MAPWIN, the Filter toggle, the same way |
/// | `GW2_MAPWIN_PICTURE=low\|medium\|high[,-<step>...]` | with MAPWIN, the Picture choice (default: high; the saved one is not read), less the steps named: corners, lift, shine, rays, edges, eyes |
/// | `GW2_MAPWIN_EVENT=on\|off` | with MAPWIN, the Event weather toggle (default: off; the saved one is not read) |
/// | `GW2_MAPWIN_FOCUS=zonetree` | with MAPWIN, frame the Collider instance nearest the camera's start point from 4x its radius, with the Collision layer on, and report its screen rectangle as `treeRect` |
/// | `GW2_SCENEGAME=1`        | force game-shader materials on the loaded scene |
/// | `GW2_AUDIOTEST=<mftIdx>` | probe/play an audio entry, log `audiotest.txt` |
/// | `GW2_VIDEOTEST=<mftIdx>` | open a Bink entry and dump frame info |
/// | `GW2_PARSETEST=<ids>`    | run the summary parsers, log `parsetest.txt` |
/// | `GW2_PIMGTEST=<mftIdx>`  | composite a PIMG atlas to `pimg_preview.bmp` |
/// | `GW2_GIZMOTEST=1`        | exercise gizmo hit-testing and dragging |
/// | `GW2_LODTEST=1`          | dump each LOD/texture-size combination |
/// | `GW2_FXTEST=1`           | dump the particle/effect pass |
/// | `GW2_CLOTHTEST=1`        | dump rest/draped/wind cloth states |
/// | `GW2_LIGHT`, `GW2_LIGHTINT`, `GW2_GLOBALLIT` | lighting scale knobs |
/// | `GW2_POSTEXP`, `GW2_POSTAMB`, `GW2_POSTGAMMA`, `GW2_AUTOEXP` | tone mapping |
/// | `GW2_EFFECTS`, `GW2_FXINTENSITY`, `GW2_WIND`, `GW2_WINDDIR` | effect rig |
/// | `GW2_LIGHTPREPASS`       | toggle the deferred light pre-pass |
/// | `GW2_MATDBG`, `GW2_CONSTDBG`, `GW2_EXPDBG`, `GW2_TEXDBG` | verbose logs |
/// | `GW2_API_KEY=<key>`      | not a debug hook: `gw2dat_cli character`'s API key when no key flag is given; read with character::take_env_secret (key_source.h), which removes it from the environment |
/// | `CASTLEMIST_PLAIN_KEYS=1` | not a debug hook: keep the API keys in the plain `api_keys.json` instead of the DPAPI store (character/key_vault.h, KEY1), app and CLI |
/// | `CASTLEMIST_KEY_DIR=<dir>` | not a debug hook: both key files (`api_keys.dpapi`, `api_keys.json`) in that folder; the tests' seam (key_vault.h) |
namespace env {

/// @brief True when @p name is set to anything at all (presence-only flag).
bool is_set(const char* name);

/// @brief Value of @p name as a bool: absent or "0" is false, anything else true.
bool flag(const char* name, bool fallback = false);

/// @brief Value of @p name parsed as a signed integer.
int32_t integer(const char* name, int32_t fallback = 0);

/// @brief Value of @p name parsed as an unsigned integer.
uint32_t unsigned_integer(const char* name, uint32_t fallback = 0);

/// @brief Value of @p name parsed as a float, ignoring values <= @p minimum.
/// @param minimum Guards against `GW2_LIGHT=0` silently blacking out the scene.
float real(const char* name, float fallback, float minimum = 0.0f);

/// @brief Raw value of @p name, or an empty string when unset.
std::string text(const char* name);

} // namespace env

/// @}

} // namespace castlemist::core
