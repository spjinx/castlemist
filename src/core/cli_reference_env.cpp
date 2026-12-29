/// @file
/// @brief The environment hooks of castlemist/core/cli_reference.h.
///
/// Every variable the programs read (src/, include/, tools/gw2dat_cli,
/// tools/gw2index). tests/test_cli_reference.cpp reads those sources and fails
/// when one is missing here, or listed here and read nowhere.

#include "cli_reference_detail.h"

namespace castlemist::cli::detail {
namespace {

constexpr const char* kSettings = "Keys and paths";
constexpr const char* kShell = "Browser shell";
constexpr const char* kStartup = "Headless startup checks";
constexpr const char* kMapWin = "Map window capture";
constexpr const char* kWindows = "Gallery and particle captures";
constexpr const char* kRender = "Rendering knobs";
constexpr const char* kLogs = "Diagnostic logs";

} // namespace

std::vector<const char*> build_hook_areas() {
    return {kSettings, kShell, kStartup, kMapWin, kWindows, kRender, kLogs};
}

std::vector<EnvHook> build_env_hooks() {
    return {
        // ---- keys and paths: not debug hooks ----
        {"GW2_API_KEY", kSettings, "<key>",
         "gw2dat_cli character's API key when no key flag is given. It is taken out of the environment before any command runs."},
        {"CASTLEMIST_PLAIN_KEYS", kSettings, "1",
         "Keep the API keys in the plain api_keys.json instead of the protected store (the app and gw2dat_cli)."},
        {"CASTLEMIST_KEY_DIR", kSettings, "<dir>", "The folder both key files and dress_looks.json are kept in; the tests' seam."},
        {"GW2_BINK_DLL", kSettings, "<bink2w64.dll>", "The Bink library the video player tries first."},
        {"GW2_DUMP_DIR", kSettings, "<dir>", "Where the headless checks below write their shots and logs."},
        {"GW2_DAT", kSettings, "<Gw2.dat>", "The archive the headless checks below load."},
        {"CASTLEMIST_AMAT_TWINS", kSettings, "<json>", "The material twin table the glTF export reads, instead of the built-in one."},

        // ---- the shell ----
        {"CASTLEMIST_SHELL", kShell, "classic", "Open the classic window instead of the browser shell (as --classic does)."},
        {"SLINT_BACKEND", kShell, "winit-femtovg|winit-software",
         "The shell's renderer. Unset, the shell asks for the GPU renderer and falls back to the software one."},
        {"CASTLEMIST_SHELL_GPU_FAILED", kShell, "1",
         "Set by the shell itself when it restarts on the software renderer; the status bar then says so."},
        {"CASTLEMIST_SHELL_TEST_GPU_STALL", kShell, "1", "Test: behave as if the GPU renderer drew no frame, to exercise that restart."},
        {"CASTLEMIST_SHELL_TOUR", kShell, "<dir>", "Walk the shell through its screens, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_CLI", kShell, "<dir>",
         "Walk the command-line reference, the command bar, an argument form and two runs, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_SET", kShell, "dialogs|dialogs-first-run|scroll|popups|unity-export", "With CASTLEMIST_SHELL_TOUR: walk this set of windows instead of the main screens."},
        {"CASTLEMIST_SHELL_TOUR_UNITY", kShell, "<export folder>", "With the unity-export tour: a folder an earlier Export to Unity wrote. Its messages are shown; nothing is written."},
        {"CASTLEMIST_SHELL_TOUR_FROM", kShell, "<step>", "With a dialog tour: start at this step."},
        {"CASTLEMIST_SHELL_TOUR_LINK", kShell, "<chat link>", "The chat link the dialog tour decodes."},
        {"CASTLEMIST_SHELL_TOUR_ONLY", kShell, "<name,...>", "With the popups tour: only these popups."},
        {"CASTLEMIST_SHELL_TOUR_ARMOR", kShell, "<baseId>", "The dyeable armour piece the popups tour opens for Dyes."},
        {"CASTLEMIST_SHELL_TOUR_FX", kShell, "<modelId>", "The effect the particle viewer tour plays."},
        {"CASTLEMIST_SHELL_TOUR_ANIM", kShell, "<dir>", "Walk the animation clip and graph viewers, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_CLIP", kShell, "<baseId>", "The clip file the animation tour opens."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_NAME", kShell, "<clip>", "The clip the animation tour plays."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_MODEL", kShell, "<fileId>", "The model the animation tour plays it on."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_GRAPH", kShell, "<baseId>", "The anic graph the animation tour opens."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_MACHINE", kShell, "N", "The machine the animation tour opens in the graph."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_STATE", kShell, "<name>", "The state the animation tour plays."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_SEQ", kShell, "<name>", "The sequence the animation tour shows."},
        {"CASTLEMIST_SHELL_TOUR_ANIM_RIGS", kShell, "<baseId,...>", "In place of the clip and graph steps: open each entry and shoot the model picker and summary."},
        {"CASTLEMIST_SHELL_TOUR_VIEWS", kShell, "<dir>",
         "Walk the image and text viewers over sample files, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_VIEWS_BASES", kShell, "<baseId,...>",
         "With the viewers tour: open these files instead of the ones it picks."},
        {"CASTLEMIST_SHELL_TOUR_AUDIO", kShell, "<dir>", "Walk the soundbank index, soundbank and sound script viewers, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_AUDIO_INDEX", kShell, "<baseId>", "The voice bank index (ABIX) the audio tour opens."},
        {"CASTLEMIST_SHELL_TOUR_AUDIO_BANK", kShell, "N", "The bank number the audio tour picks in it."},
        {"CASTLEMIST_SHELL_TOUR_AUDIO_SCRIPT", kShell, "<baseId>", "The sound script (AMSP) the audio tour opens."},
        {"CASTLEMIST_SHELL_TOUR_ANIMDOCS", kShell, "<dir>",
         "Walk the animation sequence, emote and bone scale cards, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_ANIMDOCS_SEQUENCE", kShell, "<name>", "The sequence the animation cards tour picks (default summon)."},
        {"CASTLEMIST_SHELL_TOUR_ANIMDOCS_EMOTE", kShell, "<name>", "The emote the animation cards tour picks (default shake)."},
        {"CASTLEMIST_SHELL_TOUR_PORTAL", kShell, "<dir>", "Walk the Game Content Portal viewer, the content XML view and the object tree, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_PORTAL_FILE", kShell, "<baseId>", "The Game Content Portal file (prlt) the portal tour opens."},
        {"CASTLEMIST_SHELL_TOUR_PORTAL_CONTENT", kShell, "<baseId>", "The content pack (cntc) the portal tour shows as XML."},
        {"CASTLEMIST_SHELL_TOUR_HOMESTEAD", kShell, "<dir>", "Open a homestead layout in the Map Window, use its controls, save a PNG of each step to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_HOMESTEAD_FILE", kShell, "<layout.xml>", "The layout the homestead tour opens."},
        {"CASTLEMIST_SHELL_TOUR_CINE", kShell, "<dir>", "Walk the cinematic viewer's timeline, dialogue and resources, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_CINE_BASES", kShell, "<baseId,...>", "With the cinematic tour: open these cinematics instead of the ones it picks."},
        {"CASTLEMIST_SHELL_TOUR_COMPOSITE", kShell, "<dir>", "Walk the composite data viewer, save a PNG of each view to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_COMPOSITE_RACE", kShell, "<name>", "The race the composite tour shows (AsuraMale otherwise)."},
        {"CASTLEMIST_SHELL_TOUR_COMPOSITE_FILTER", kShell, "<text>", "The parts filter the composite tour shows (coat otherwise)."},
        {"CASTLEMIST_SHELL_TOUR_WEB", kShell, "<dir>",
         "Walk the web browser viewers (ICU data, a resource pack, a V8 snapshot, a Flash movie), save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_AMAT", kShell, "<dir>", "Walk the material viewer over a material file, save a PNG of each view to <dir>, then quit."},
        {"CASTLEMIST_SHELL_TOUR_AMAT_FILE", kShell, "<fileId>", "The material file (AMAT) the material tour opens."},
        {"CASTLEMIST_SHELL_WHATS_NEW_TOUR", kShell, "<dir>", "Walk the What's new window, save a PNG of each stop to <dir>, then quit."},
        {"CASTLEMIST_SHELL_MANIFESTS_TOUR", kShell, "<dir>", "Walk the Manifests window, save a PNG of each stop to <dir>, then quit."},
        {"CASTLEMIST_LOCAL_DAT", kShell, "<Local.dat>", "The Local.dat the Manifests window reads, instead of the game's own."},
        {"CASTLEMIST_SHELL_TOOLS_TOUR", kShell, "<dir>", "Walk the NPC catalogue and Character Ripper windows, save a PNG of each to <dir>, then quit."},
        {"CASTLEMIST_SHELL_ARMOR_TOUR", kShell, "<dir>", "Walk the Armor sets window, save a PNG of each stop and a set in each export format to <dir>, then quit."},
        {"CASTLEMIST_SHELL_PHOTO_TOUR", kShell, "<dir>", "Walk photo mode with a made-up character, save its photos and a PNG of each step to <dir>, then quit."},
        {"CASTLEMIST_SHELL_CHAR_TOUR", kShell, "<dir>", "Walk the Character Creation window with made-up characters, save a PNG of each step to <dir>, then quit."},
        {"CASTLEMIST_TOOLS_TOUR_NPC", kShell, "<id>", "The NPC the tools tour previews."},
        {"CASTLEMIST_RIPPER_FIXTURE", kShell, "<dir>", "Test: the Character Ripper reads this offline fixture account instead of the GW2 API."},
        {"CASTLEMIST_SHELL_TOUR_MODEL", kShell, "<baseId>", "The model the tour opens, instead of the one it picks."},
        {"CASTLEMIST_SHELL_TOUR_TEXTURE", kShell, "<baseId>", "The texture the tour opens."},
        {"CASTLEMIST_SHELL_TOUR_MAP", kShell, "<baseId>", "The map the tour opens."},
        {"CASTLEMIST_SHELL_STREAM", kShell, "1", "With the tour: the streaming checks (the list while it is still filling) instead of the screens."},
        {"CASTLEMIST_SHELL_BENCH", kShell, "1|list", "With the tour: also time scrolling and the model view; \"list\" times the start, categories, search and sorting instead of the shots, and logs the memory in use."},
        {"CASTLEMIST_LIST_TRACE", kShell, "<file>", "Append one line per change of the classic list's rows, selection or view."},

        // ---- headless checks at startup ----
        {"GW2_AUTOLOAD", kStartup, "<mftIndex>", "Load the archive, show that entry and save shots of it (shot_bind.bmp, shot_shader.bmp...)."},
        {"GW2_GAMESHOT", kStartup, "1", "With GW2_AUTOLOAD: also draw the entry on the Game 1:1 surface (shot_game11.bmp)."},
        {"GW2_CONTENTSHOT", kStartup, "<n>", "With GW2_AUTOLOAD on a cntc entry: turn Game 1:1 on, open its first n model assets and shoot each (shot_content_<i>_<fileId>_game11.bmp)."},
        {"GW2_ORBIT", kStartup, "yaw,pitch", "With GW2_AUTOLOAD: turn the camera, in radians."},
        {"GW2_ZOOM", kStartup, "<factor>", "With GW2_AUTOLOAD: zoom the camera."},
        {"GW2_LIGHTINT", kStartup, "<x>", "With GW2_AUTOLOAD: the viewer's light intensity."},
        {"GW2_CLIPSHOT", kStartup, "<clip>:<t>,<t>", "With GW2_AUTOLOAD: shots of a clip at those seconds (\"rest\" for no clip)."},
        {"GW2_RELOADSEQ", kStartup, "<mft>[@<clip>:<t>],...", "Load each entry in turn in one process and shoot it, to catch state a load leaves behind."},
        {"GW2_SCROLLTEST", kStartup, "<ms>", "With GW2_AUTOLOAD: a second shader shot that long after the first (scrolling UVs differ)."},
        {"GW2_DYES", kStartup, "id/material,...", "With GW2_AUTOLOAD: re-dye armour or a mount in place, as the Dyes window does, and shoot it."},
        {"GW2_MATTEST", kStartup, "<model fileId>", "With GW2_AUTOLOAD: run the Materials window's self-test with that donor model."},
        {"GW2_GIZMOTEST", kStartup, "1", "With GW2_AUTOLOAD: exercise the move, rotate and scale gizmo and its hit test."},
        {"GW2_COLORBY", kStartup, "1", "With GW2_AUTOLOAD: Shader shots at a pinned time coloured by submesh, material and UV island, their legends (also for the LOD row) in colorby.txt, and shading shots before and after to compare."},
        {"GW2_LODTEST", kStartup, "1", "With GW2_AUTOLOAD: wireframe shots at the first and the last LOD, and a reduced-texture shot."},
        {"GW2_FXTEST", kStartup, "1", "With GW2_AUTOLOAD: warm the particle effects and save two frames, to show they animate."},
        {"GW2_CLOTHTEST", kStartup, "1", "With GW2_AUTOLOAD: run the cloth simulation and log how far the mesh moved."},
        {"GW2_NPCTEST", kStartup, "<npc id>", "Show an NPC as the NPC catalogue's Open model does."},
        {"GW2_SCENE", kStartup, "<mftIndex>", "Build a test scene (a grid of that model) to check the map scene renderer."},
        {"GW2_SCENEGAME", kStartup, "1", "With GW2_SCENE: also use the game-shader materials."},
        {"GW2_AUDIOTEST", kStartup, "<mftIndex>", "Detect, decode and play an audio entry, and log the result (audiotest.txt)."},
        {"GW2_VIDEOTEST", kStartup, "<baseId,...>", "Open each entry as a Bink video, decode frames, seek, and save a frame."},
        {"GW2_PARSETEST", kStartup, "<baseId,...>", "Run the text summary parsers on each entry and log what they found (parsetest.txt)."},
        {"GW2_PIMGTEST", kStartup, "<mftIndex>", "Composite a paged-image atlas and save it."},

        // ---- the map window, headless ----
        {"GW2_MAPWIN", kMapWin, "<map fileId>",
         "Open the Map window on that map, wait for its models (at most 600 s), save one 1280x720 frame and a stats line, then quit."},
        {"GW2_MAPWIN_SHOT", kMapWin, "<bmp>", "Where the frame goes (shot_mapwin.bmp in the dump folder otherwise)."},
        {"GW2_MAPWIN_SHADING", kMapWin, "geometry|shader|ingame", "The shading mode (Materials otherwise)."},
        {"GW2_MAPWIN_FOG", kMapWin, "on|off", "The Fog toggle (on otherwise)."},
        {"GW2_MAPWIN_SKY", kMapWin, "day|night|off,approx|proven", "The sky's time of day and bake, such as \"night,proven\"."},
        {"GW2_MAPWIN_TIME", kMapWin, "<seconds>", "Freeze the material clock at that time."},
        {"GW2_MAPWIN_FOCUS", kMapWin, "animated|props|prop:<model file id>[:<n>[:<gap>]]|zonetree|horizon|foliage|foliagemax|forest|effects[:<model file id>]|homestead|eye:x,y,z,turn,tilt",
         "What the camera frames, instead of the whole map."},
        {"GW2_MAPWIN_HOMESTEAD", kMapWin, "<layout.xml>",
         "Place this homestead decoration layout on the map (needs content_map.bin beside the program)."},
        {"GW2_MAPWIN_FOLIAGE", kMapWin, "off|colliders|all", "The Foliage layer."},
        {"GW2_MAPWIN_FOLIAGE_SCALE", kMapWin, "<x>", "The foliage density scale."},
        {"GW2_MAPWIN_EFFECTS", kMapWin, "on|off", "The Effects toggle: the props' fire, smoke and water (off otherwise)."},
        {"GW2_MAPWIN_SHADER_RANGE", kMapWin, "<distance>", "How far from the camera placements keep their game shaders."},
        {"GW2_MAPWIN_SHADER_MAX", kMapWin, "<n>", "The most placements that keep their game shaders."},
        {"GW2_MAPWIN_WATER", kMapWin, "materials", "In-game shading keeps the Materials preset's water."},
        {"GW2_MAPWIN_BENCH", kMapWin, "<frames>", "Frames timed after the shot (30 otherwise, 0 for none)."},

        // ---- other windows, headless ----
        {"GW2_GALLERY", kWindows, "ui-candidates", "Open the Texture Gallery on the window-art filter."},
        {"GW2_GALLERY_SHOT", kWindows, "<png>", "With GW2_GALLERY: capture the gallery once it settles."},
        {"GW2_GALLERY_QUIT", kWindows, "1", "With GW2_GALLERY_SHOT: then close the app."},
        {"GW2_PARTICLES", kWindows, "<model fileId>", "Open the Particle Browser on that model."},
        {"GW2_PARTICLES_SOLO", kWindows, "<emitter>", "With GW2_PARTICLES: show only that emitter."},
        {"GW2_PARTICLES_SHOT", kWindows, "<png>", "With GW2_PARTICLES: capture the window and the preview."},
        {"GW2_PARTICLES_QUIT", kWindows, "1", "With GW2_PARTICLES_SHOT: then close the app."},

        // ---- rendering knobs ----
        {"GW2_LIGHT", kRender, "<x>", "Scale of the game-shader light."},
        {"GW2_GLOBALLIT", kRender, "0..255", "The grey level standing in for the engine's light buffer (110 otherwise)."},
        {"GW2_LIGHTPREPASS", kRender, "0|1", "Turn the light pre-pass off or on."},
        {"GW2_POSTEXP", kRender, "<x>", "Post-process exposure."},
        {"GW2_POSTAMB", kRender, "<x>", "Post-process ambient."},
        {"GW2_POSTGAMMA", kRender, "<x>", "Post-process gamma."},
        {"GW2_AUTOEXP", kRender, "1", "Pick the exposure from the model's mean albedo (off otherwise)."},
        {"GW2_EFFECTS", kRender, "0|1", "Hide or show particle effects."},
        {"GW2_FXINTENSITY", kRender, "<x>", "Brightness of the particle effects."},
        {"GW2_WIND", kRender, "<x>", "Wind gust strength for the effects."},
        {"GW2_WINDDIR", kRender, "x,y,z", "Wind direction for the effects."},
        {"GW2_GAME11_TIME", kRender, "<seconds>", "Pin the Game 1:1 surface's clock."},
        {"GW2_GAME11_UNIFORM_LIMIT", kRender, "<n>", "Test: a smaller uniform budget for the Game 1:1 surface."},

        // ---- logs on stderr ----
        {"GW2_MATDBG", kLogs, "1", "Log each material's shader choice."},
        {"GW2_CONSTDBG", kLogs, "1", "Log each material constant that overrides a shader uniform."},
        {"GW2_EXPDBG", kLogs, "1", "Log the exposure GW2_AUTOEXP picks."},
        {"GW2_TEXDBG", kLogs, "1", "Log each material's texture file ids."},
        {"GW2_LIGHTDBG", kLogs, "1", "Log the light buffer's distribution."},
        {"AMATDBG", kLogs, "1", "Log every effect and pass considered while a material's shaders are picked."},
        {"CASTLEMIST_BGFX_TRACE", kLogs, "1|<name.ext>",
         "Append a one-frame trace of the Game 1:1 draws to a file in the temp folder (castlemist-bgfx-trace.log, or the plain file name given)."},
        {"CM_RECIPE_DEBUG", kLogs, "1", "Log the shader terms the recipe reader could not classify."},
    };
}

} // namespace castlemist::cli::detail
