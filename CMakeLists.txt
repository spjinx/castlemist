cmake_minimum_required(VERSION 3.21)

project(castlemist
    VERSION     0.7.0
    DESCRIPTION "Guild Wars 2 .dat explorer (Win32 + Direct3D 11)"
    LANGUAGES   C CXX
)

# =============================================================================
# castlemist is built as a stack of small libraries, one per layer, so that
# each layer compiles, tests and documents on its own:
#
#   app     WinMain, the process entry point                     (executable)
#    +-- ui       Win32 shell: window procs, widgets, layout, content browser
#         +-- render   Direct3D 11 image/model/scene renderers
#         |    +-- sim      the reverse-engineered GW2 cloth solver
#         +-- exportgltf  binary glTF (.glb) writer (models, maps, animation)
#         +-- extract  MFT entry -> previewable payload (the format dispatcher)
#         |    +-- media    audio (dr_mp3/stb_vorbis) and Bink video playback
#         |    +-- format   single-format decoders (dds, strs, chat links, ...)
#         +-- db       SQLite reader for the index tools/gw2index builds
#              +-- core     byte readers and other dependency-free helpers
#                   +-- native  GW2 dat/MFT, method-0 codec, ATEX, MODL, granny
#
# Dependencies point downward only. Nothing below `ui` may include a ui header,
# and nothing below `render` may touch Direct3D.
# =============================================================================

if (NOT WIN32)
    message(FATAL_ERROR "castlemist is a Win32 / Direct3D 11 application.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "" FORCE)
endif()

# Everything runnable lands in one directory: the exe, the layer DLLs and the
# toolchain runtime next to each other, so the build tree is also the run tree.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/lib")

# -----------------------------------------------------------------------------
# Options
# -----------------------------------------------------------------------------

option(CASTLEMIST_SHARED_LAYERS
       "Build each layer as its own DLL (fast incremental relinks)" ON)
option(CASTLEMIST_BUILD_TESTS "Build the unit tests"            ON)
option(CASTLEMIST_BUILD_TOOLS "Build the CLI tools under tools/" ON)
option(CASTLEMIST_BUILD_DOCS  "Add the 'docs' target (needs Doxygen)" OFF)
option(CASTLEMIST_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

add_compile_definitions(UNICODE _UNICODE)

if (CASTLEMIST_WARNINGS_AS_ERRORS AND (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang"))
    add_compile_options(-Wall -Wextra -Wno-unused-parameter -Werror)
endif()

include(Layers)
include(Externals)
include(Brotli)     # the optional brotli decoder DLL for Chromium resource packs
include(GateManifest)   # <build>/gate_config.json for the verification gates (docs/testing.md, "Verification gates")
castlemist_gate_input(external_dir "${CASTLEMIST_EXTERNAL_DIR}")

# The bgfx Guild Wars 2 itself vendors, pinned and fingerprint-checked.
#
# Two consumers now: the 1:1 tools under tools/viewer/gw2bgfx, and the app's
# "Game 1:1" surface (src/render/gw2bgfx_view.cpp), which runs the same path on
# its own bgfx device inside a child window. The application's original
# Direct3D 11 renderer is untouched and remains the default -- the bgfx surface
# is a second, independent view for comparing against it.
#
# No longer gated on CASTLEMIST_BUILD_TOOLS, since the app itself wants it. A
# clone without external/bgfx still configures: gw2bgfx_view.cpp compiles to a
# stub whose available() returns false, and the UI hides the mode.
if (EXISTS "${CASTLEMIST_EXTERNAL_DIR}/bgfx/src")
    include(Bgfx)
    set(CASTLEMIST_HAVE_BGFX ON)

    # The backend-agnostic half of the 1:1 renderer: AMAT effect selection and
    # the bgfx draw-state composition. Declared here rather than in
    # tools/CMakeLists.txt so the render layer can link it too.
    add_library(gw2bgfx_core STATIC
        tools/viewer/gw2bgfx/amat_effect.cpp
        tools/viewer/gw2bgfx/bgfx_draw.cpp)
    target_include_directories(gw2bgfx_core PUBLIC tools/viewer/gw2bgfx)
    target_link_libraries(gw2bgfx_core PUBLIC ext::bgfx)
    set_target_properties(gw2bgfx_core PROPERTIES FOLDER "castlemist/tools")
    castlemist_gate_input(bgfx_dir "${BGFX_DIR}")
else()
    castlemist_gate_omit("gw2bgfx_selftest, the Game 1:1 surface and its render test (gw2bgfx_reload.*)"
        "no ${CASTLEMIST_EXTERNAL_DIR}/bgfx/src")
endif()

message(STATUS "castlemist: build type   = ${CMAKE_BUILD_TYPE}")
message(STATUS "castlemist: layer kind   = ${CASTLEMIST_LAYER_KIND}")

# -----------------------------------------------------------------------------
# Layers (bottom-up). Each one arrives with its own tests; see docs/architecture.md.
# -----------------------------------------------------------------------------

# core is the dependency-free bottom layer: byte readers, packfile traversal,
# text, env hooks. It includes nothing from native. native sits on core so its
# parsers can use the checked readers (castlemist::core::Bytes); the edge is
# declared here rather than relied on through include paths, so the shared
# (DLL) and static link orders both see it.
castlemist_add_layer(core)
target_link_libraries(castlemist_core PRIVATE dxgi advapi32 cabinet)

castlemist_add_layer(native DEPS castlemist::core ext::json)

# fx: the GW2 client's effect maths (particles, streaks, lightning) as pure functions.
castlemist_add_layer(fx     DEPS castlemist::core)

castlemist_add_layer(format DEPS castlemist::core castlemist::native
                                 ext::jpegturbo ext::webp ext::avif ext::stb
                                 windowscodecs ole32 oleaut32 uuid)

# character talks to the public GW2 API (WinHTTP) and resolves a character's
# equipment through format's content map. No UI dependency. crypt32: DPAPI for
# the protected API key store (key_vault, KEY1); shell32/ole32: %APPDATA%.
castlemist_add_layer(character DEPS castlemist::format ext::json winhttp crypt32 shell32 ole32)

# db also builds the index (index_builder), which reads the archive directly and
# resolves chunk struct variants from the JSON template.
castlemist_add_layer(db     DEPS castlemist::core castlemist::native ext::sqlite ext::json)

# addon: add-ons, programs of other people that show a kind of file: their addon.json, the switch
# of each, a run in a process of its own, and the checked readers of what comes back. No window.
castlemist_add_layer(addon  DEPS castlemist::core castlemist::db castlemist::format ext::json)

castlemist_add_layer(media  DEPS castlemist::core castlemist::native
                                 ext::drlibs ext::stb
                                 winmm version)

# extract now also consults the gw2index DB (castlemist::db::lookup) to route
# entry detection off its pre-computed type/container/chunks before falling
# back to magic/chunk sniffing -- see entry_extractor.cpp's DB-first routing.
castlemist_add_layer(extract DEPS castlemist::format castlemist::media
                                  castlemist::native castlemist::db)

# fxsim: the reference particle sim (fx maths over a ModelPreview), for the browser and Unity checks.
castlemist_add_layer(fxsim DEPS castlemist::extract castlemist::fx ext::json)

# sim sits beside render rather than under it, but it does need extract's mesh
# types: the solver is fed a ModelMeshCPU straight out of model extraction.
castlemist_add_layer(sim    DEPS castlemist::extract ext::glm)

# world turns a GW2 map into one renderer-free WorldScene (terrain, props,
# collision, water, environment) on top of extract's parsers.
castlemist_add_layer(world DEPS castlemist::extract ext::json)

# exportgltf also sits beside render: it turns the same CPU ModelPreview
# payloads into a binary glTF (.glb) -- a precisely specified, Khronos-ratified
# format, unlike FBX's undocumented binary container. Needs extract's types,
# stb_image_write.h (from the same ext::stb checkout format/media already use)
# to encode embedded textures as PNGs, and ext::json (already used by
# native/db) to build the glTF JSON chunk without hand-rolled escaping. world
# is for export_world_gltf, which writes a WorldScene (world never depends back).
castlemist_add_layer(exportgltf DEPS castlemist::extract castlemist::world castlemist::fxsim ext::stb ext::json)
# Recorded in the VRChat export's materials.json.
target_compile_definitions(castlemist_exportgltf PRIVATE CASTLEMIST_VERSION_STRING="${PROJECT_VERSION}")
# The AMAT twin table is read from beside the exe first, then from this source tree. A release
# package turns the fallback off, so no folder of the build machine is compiled into the exes.
option(CASTLEMIST_SOURCE_TREE_TWINS "Fall back to the source tree's amat_twins.json" ON)
if (CASTLEMIST_SOURCE_TREE_TWINS)
    target_compile_definitions(castlemist_exportgltf PRIVATE
        CASTLEMIST_AMAT_TWINS_JSON="${PROJECT_SOURCE_DIR}/tools/unity/Castlemist/Editor/Data/amat_twins.json")
endif()

# npc: NPC catalogue (cntc pack reader + catalogue) on top of extract/exportgltf.
castlemist_add_layer(npc DEPS castlemist::extract castlemist::exportgltf castlemist::ripper ext::json)

# skillfx: GW2 skill visual effects (content links, arcdps log pairing) exported for Unity.
castlemist_add_layer(skillfx DEPS castlemist::extract castlemist::exportgltf castlemist::format ext::json ext::stb)

# ripper turns a character manifest into exported pieces: composite lookup,
# dye baking and atlas cropping on top of extract + exportgltf. world is for the mover.
castlemist_add_layer(ripper DEPS castlemist::character castlemist::extract castlemist::exportgltf
                                 castlemist::format castlemist::db castlemist::world ext::json ext::stb)
# The commit the ripper was built from (avatar manifest castlemistCommit), regenerated
# on every build; see cmake/BuildCommit.cmake. Only src/ripper/build_commit.cpp includes it.
find_package(Git QUIET)
set(CASTLEMIST_BUILD_COMMIT_H "${CMAKE_BINARY_DIR}/generated/ripper/castlemist_build_commit.h")
add_custom_target(castlemist_build_commit
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DOUTPUT=${CASTLEMIST_BUILD_COMMIT_H}"
            "-DGIT_EXECUTABLE=${GIT_EXECUTABLE}" "-DARCHIVE_COMMIT=${CASTLEMIST_ARCHIVE_COMMIT}" -P "${PROJECT_SOURCE_DIR}/cmake/BuildCommit.cmake"
    BYPRODUCTS "${CASTLEMIST_BUILD_COMMIT_H}"
    COMMENT "castlemist build commit"
    VERBATIM)
add_dependencies(castlemist_ripper castlemist_build_commit)
target_include_directories(castlemist_ripper PRIVATE "${CMAKE_BINARY_DIR}/generated/ripper")

# armor: the game's armor skins grouped into sets (pure, on the content map's facts), and a
# set dressed on a race body through the ripper's assembler. No window code.
castlemist_add_layer(armor DEPS castlemist::ripper castlemist::character castlemist::format ext::json)

# render reads exportgltf's material rules (profile_for, alpha_tested,
# decode_blend) so the map view's prop alpha modes match the glTF export.
# exportgltf is CPU-only and never depends back on render.
castlemist_add_layer(render DEPS castlemist::extract castlemist::sim castlemist::fxsim castlemist::world castlemist::exportgltf
                                 d3d11 dxgi d3dcompiler dxguid)

# The "Game 1:1" surface. PRIVATE: nothing above render needs bgfx headers --
# gw2bgfx_view.h is plain C++ and the UI only ever calls available().
if (CASTLEMIST_HAVE_BGFX)
    target_link_libraries(castlemist_render PRIVATE gw2bgfx_core ext::xatlas)
    target_compile_definitions(castlemist_render PRIVATE CASTLEMIST_HAVE_BGFX=1)

    # bgfx.cpp defines two __declspec(dllexport) globals -- NvOptimusEnablement
    # and AmdPowerXpressRequestHighPerformance, the driver hints that ask a
    # laptop for its discrete GPU. On MinGW an explicit dllexport anywhere in a
    # DLL switches OFF ld's "export everything" default, and WINDOWS_EXPORT_ALL_
    # SYMBOLS relies on exactly that default: linking bgfx in dropped the render
    # layer's export table from hundreds of symbols to those two, and every
    # castlemist::render call from the ui layer failed to link.
    #
    # Passing the flag explicitly forces the behaviour back on rather than
    # leaving it as a default ld withdraws. The vendored bgfx tree is pinned and
    # fingerprint-checked, so it is not ours to patch.
    if (MINGW AND CASTLEMIST_SHARED_LAYERS)
        target_link_options(castlemist_render PRIVATE -Wl,--export-all-symbols)
    endif()
endif()

# uxtheme: SetWindowTheme, for the dark scroll bars and list headers.
# dwmapi is *not* linked -- DwmSetWindowAttribute is resolved with GetProcAddress
# so the exe still starts on a Windows without it.
castlemist_add_layer(ui     DEPS castlemist::render castlemist::db castlemist::extract
                                 castlemist::exportgltf castlemist::character castlemist::ripper castlemist::npc castlemist::armor
                                 castlemist::skillfx castlemist::addon ext::imgui comctl32 comdlg32 shell32 ole32 user32 gdi32 advapi32 uxtheme)

set_source_files_properties(src/ui/shell_problem.cpp PROPERTIES COMPILE_DEFINITIONS "CASTLEMIST_VERSION_STRING=\"${PROJECT_VERSION}\"")

# -----------------------------------------------------------------------------
# Resources: the icon, the version block and the manifest
#
# Compiled with an explicit custom command rather than by adding the .rc to the
# target, because MinGW's windres assembles its preprocessor invocation as an
# unquoted shell string. CMake would hand it every include directory of the
# target, and the first one containing a space -- which, on Windows, is most of
# them -- kills the preprocessor with a "not recognized as an internal or
# external command" that names half a path. Here windres gets no -I and no -D
# at all: the version and the asset paths are substituted into the .rc at
# configure time instead.
# -----------------------------------------------------------------------------

include(Resources)

# -----------------------------------------------------------------------------
# The browser shell (src/shell/): castlemist.exe's main window
#
# With the shell, castlemist.exe opens the Slint browser -- the categorised tree,
# the list, the preview and the status bar. `castlemist.exe --classic` (or
# CASTLEMIST_SHELL=classic, or Help > Use the classic window next time) still
# opens the classic window, and so does every GW2_* headless debug hook. The
# shell needs Rust to build (cmake/RustProbe.cmake says what exactly).
#
# CASTLEMIST_SLINT_SHELL is AUTO, ON or OFF:
#   AUTO (default) builds the shell when cargo, rustc and the GNU Rust target are
#        there; otherwise the classic window only, with a WARNING saying so and
#        how to get the shell -- never a configure error;
#   ON   builds the shell; without Rust the configure stops with what to install;
#   OFF  builds the classic window only; nothing is fetched, no Rust is needed.
# CASTLEMIST_SHELL_BUILT says which one this build tree got.
# -----------------------------------------------------------------------------
set(CASTLEMIST_SLINT_SHELL AUTO CACHE STRING
    "Build the Slint browser shell: AUTO (when Rust is installed), ON (Rust required) or OFF (classic window only)")
set_property(CACHE CASTLEMIST_SLINT_SHELL PROPERTY STRINGS AUTO ON OFF)
string(TOUPPER "${CASTLEMIST_SLINT_SHELL}" _cm_shell_mode)
if (_cm_shell_mode STREQUAL "AUTO")
    include(RustProbe)
    castlemist_probe_rust(_cm_rust_ok _cm_rust_why)
    if (_cm_rust_ok)
        set(CASTLEMIST_SHELL_BUILT ON)
        message(STATUS "Browser shell: ON (CASTLEMIST_SLINT_SHELL=AUTO found Rust)")
    else()
        set(CASTLEMIST_SHELL_BUILT OFF)
        message(WARNING
            "Browser shell: OFF -- CASTLEMIST_SLINT_SHELL=AUTO did not find Rust, so castlemist.exe is the "
            "classic window only. ${_cm_rust_why} Then configure again (or pass -DCASTLEMIST_SLINT_SHELL=ON "
            "to make a missing Rust an error).")
    endif()
elseif (_cm_shell_mode MATCHES "^(ON|TRUE|YES|Y|1)$")
    set(CASTLEMIST_SHELL_BUILT ON)
    message(STATUS "Browser shell: ON (CASTLEMIST_SLINT_SHELL=ON)")
elseif (_cm_shell_mode MATCHES "^(OFF|FALSE|NO|N|0)$")
    set(CASTLEMIST_SHELL_BUILT OFF)
    message(STATUS "Browser shell: OFF (CASTLEMIST_SLINT_SHELL=OFF): the classic window only")
else()
    message(FATAL_ERROR "CASTLEMIST_SLINT_SHELL is '${CASTLEMIST_SLINT_SHELL}': use AUTO, ON or OFF.")
endif()
if (CASTLEMIST_SHELL_BUILT)
    include(Slint)
    # The shell sits on top of ui and reaches the classic application only through
    # castlemist/ui/shell_*.h.
    castlemist_add_layer(shell STATIC DEPS castlemist::ui Slint::Slint ext::stb)
    # Shown in the About box.
    target_compile_definitions(castlemist_shell PRIVATE CASTLEMIST_VERSION_STRING="${PROJECT_VERSION}")
    # The category icons go into the program, not the paths of this machine's files.
    set_property(TARGET castlemist_shell PROPERTY SLINT_EMBED_RESOURCES embed-files)
    # shell.slint becomes one 22 MB .cpp, which sits alone at the end of every
    # Debug build. Debug asks Slint for several smaller files so they compile side
    # by side, and a changed text or colour compiles one of them only. Other build
    # types keep the single file: Slint's docs say splitting costs the optimiser some
    # visibility. 0 here means "leave Slint's default".
    set(_cm_shell_units_default 0)
    set(_cm_tools_units_arg "")
    set(_cm_map_units_arg "")
    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(_cm_shell_units_default 16)
        set(_cm_tools_units_arg COMPILATION_UNITS 4)
        set(_cm_map_units_arg COMPILATION_UNITS 3)
    endif()
    set(CASTLEMIST_SLINT_SHELL_UNITS "${_cm_shell_units_default}" CACHE STRING
        "How many .cpp files Slint writes for shell.slint (0 = Slint's default, one)")
    set(_cm_shell_units_arg "")
    if (CASTLEMIST_SLINT_SHELL_UNITS GREATER 1)
        set(_cm_shell_units_arg COMPILATION_UNITS ${CASTLEMIST_SLINT_SHELL_UNITS})
    endif()
    slint_target_sources(castlemist_shell src/shell/ui/shell.slint EDITION 1.19 ${_cm_shell_units_arg})
    # The tool windows, in a namespace of their own: both files export Theme.
    slint_target_sources(castlemist_shell src/shell/ui/tools.slint NAMESPACE cmtools EDITION 1.19 ${_cm_tools_units_arg})
    # The shell's tool windows (src/shell/shell_tools.h), each in a namespace of its own.
    slint_target_sources(castlemist_shell src/shell/ui/photo.slint NAMESPACE cmphoto EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/pose.slint NAMESPACE cmpose EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/dyes.slint NAMESPACE cmdyes EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/print.slint NAMESPACE cmprint EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/simple_obj.slint NAMESPACE cmsimple EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/map_window_ui.slint NAMESPACE castlemist_map_ui EDITION 1.19 ${_cm_map_units_arg})
    slint_target_sources(castlemist_shell src/shell/ui/particle_viewer_ui.slint NAMESPACE castlemist_fx_ui EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/manifests.slint NAMESPACE cmmanifests EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/music.slint NAMESPACE cmmusic EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/unused_files.slint NAMESPACE cmunused EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/picture_search.slint NAMESPACE cmpicture EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/spoken.slint NAMESPACE cmspoken EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/achievements.slint NAMESPACE cmachieve EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/gem_store.slint NAMESPACE cmgems EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/file_compare.slint NAMESPACE cmcompare EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/museum.slint NAMESPACE cmmuseum EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/builds.slint NAMESPACE cmbuilds EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/world_map.slint NAMESPACE cmworld EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/map_piece.slint NAMESPACE cmpiece EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/collectibles.slint NAMESPACE cmcollect EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/mounts.slint NAMESPACE cmmounts EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/emotes.slint NAMESPACE cmemotes EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/one_page.slint NAMESPACE cmonepage EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/books.slint NAMESPACE cmbooks EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/talks.slint NAMESPACE cmtalks EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/transformations.slint NAMESPACE cmtransform EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/problem.slint NAMESPACE cmproblem EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/recipes.slint NAMESPACE cmrecipes EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/stories.slint NAMESPACE cmstories EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/favorites.slint NAMESPACE cmfavorites EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/chat_links.slint NAMESPACE cmchatlinks EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/emblem.slint NAMESPACE cmemblem EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/skill_preview.slint NAMESPACE cmskills EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/addons.slint NAMESPACE cmaddons EDITION 1.19)
    slint_target_sources(castlemist_shell src/shell/ui/prop_finder.slint NAMESPACE cmprops EDITION 1.19)

    # MinGW takes 45-65 minutes to compile the generated shell with -g, about 6
    # with -O1 -g0. Leave handwritten code at the normal Debug settings.
    option(CASTLEMIST_SLINT_DEBUG_INFO "Use normal Debug flags for Slint-generated C++" OFF)
    get_target_property(_cm_shell_sources castlemist_shell SOURCES)
    set(_cm_slint_sources ${_cm_shell_sources})
    list(FILTER _cm_slint_sources INCLUDE REGEX "(^|/)slint_generated_[^/]+[.]cpp$")
    list(FILTER _cm_shell_sources EXCLUDE REGEX "(^|/)slint_generated_[^/]+[.]cpp$")
    if (MINGW AND NOT CASTLEMIST_SLINT_DEBUG_INFO)
        set_property(SOURCE ${_cm_slint_sources} APPEND PROPERTY COMPILE_OPTIONS
            "$<$<CONFIG:Debug>:-O1;-g0>")
    endif()
    # Slint writes much code, and a window runs most of it only once: -Os makes it
    # 40 % smaller than -O3 and compiles in half the time. Drawing and layout are
    # in slint_cpp.dll and in the handwritten files, which stay as they are.
    if (MINGW)
        set_property(SOURCE ${_cm_slint_sources} APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>")
    endif()

    # All windows' generated .cpp files go into a library of their own. It needs
    # nothing but Slint, so these slow files compile beside the other layers
    # instead of after them. A new window needs only its slint_target_sources line.
    set_property(TARGET castlemist_shell PROPERTY SOURCES ${_cm_shell_sources})
    add_library(castlemist_shell_slint STATIC ${_cm_slint_sources})
    target_link_libraries(castlemist_shell_slint PUBLIC Slint::Slint)
    set_target_properties(castlemist_shell_slint PROPERTIES FOLDER "castlemist")
    target_link_libraries(castlemist_shell PUBLIC castlemist_shell_slint)

    # shell.h is a 9 MB generated header and nearly every shell file needs it, so it
    # is read once per build, together with big headers that never change. Put no
    # header of ours in this list: a change to it would compile the whole shell again.
    target_precompile_headers(castlemist_shell PRIVATE
        <windows.h>
        <algorithm> <chrono> <cmath> <filesystem> <fstream> <functional> <map> <memory>
        <mutex> <optional> <set> <sstream> <string> <thread> <unordered_map> <vector>
        <nlohmann/json.hpp>
        "${CMAKE_CURRENT_BINARY_DIR}/shell.h")
    # ccache reads each file without the precompiled header first, which takes longer
    # than compiling it with one, and would store the 800 MB header for every edit.
    if (CMAKE_CXX_COMPILER_LAUNCHER MATCHES "ccache")
        set_property(TARGET castlemist_shell PROPERTY CXX_COMPILER_LAUNCHER "")
    endif()
endif()

file(GLOB_RECURSE APP_SRCS CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/app/*.cpp")
add_executable(castlemist WIN32 ${APP_SRCS} ${CASTLEMIST_RES_OBJ})
target_link_libraries(castlemist PRIVATE castlemist::ui)
target_include_directories(castlemist PRIVATE "${PROJECT_SOURCE_DIR}/src/app")
if (CASTLEMIST_SHELL_BUILT)
    target_link_libraries(castlemist PRIVATE castlemist::shell)
    target_compile_definitions(castlemist PRIVATE CASTLEMIST_HAVE_SLINT_SHELL=1)
    castlemist_slint_runtime(castlemist)
endif()
castlemist_link_runtime(castlemist)
castlemist_brotli_runtime(castlemist)

# The Slint prototype the shell grew from (proto/slint/). Off by default: nothing
# depends on it. It shares the shell's Slint (cmake/Slint.cmake).
option(CASTLEMIST_PROTO_SLINT "Build cm_proto_slint, the Slint browser-shell prototype (fetches Slint, needs Rust)" OFF)
if (CASTLEMIST_PROTO_SLINT)
    add_subdirectory(proto/slint)
endif()
# The GPU-renderer repro (proto/slint-d3d-repro/): a Slint window plus one native
# D3D11 child, the smallest case of the shell's embedded 3D view.
if (CASTLEMIST_SHELL_BUILT)
    add_subdirectory(proto/slint-d3d-repro)
endif()

# -----------------------------------------------------------------------------
# Tests and documentation
# -----------------------------------------------------------------------------

if (CASTLEMIST_BUILD_TESTS AND EXISTS "${PROJECT_SOURCE_DIR}/tests/CMakeLists.txt")
    enable_testing()
    add_subdirectory(tests)
endif()

if (CASTLEMIST_BUILD_TOOLS AND EXISTS "${PROJECT_SOURCE_DIR}/tools/CMakeLists.txt")
    add_subdirectory(tools)
elseif (CASTLEMIST_HAVE_BGFX)
    # tools/CMakeLists.txt registers gw2bgfx_selftest; without it the bgfx tree alone adds no test.
    castlemist_gate_omit("gw2bgfx_selftest" "CASTLEMIST_BUILD_TOOLS is OFF")
endif()

if (CASTLEMIST_BUILD_TESTS)
    castlemist_gate_write()
endif()

if (CASTLEMIST_BUILD_DOCS)
    include(Docs)
endif()

# Unity Package Manager tarballs of tools/unity (not in the default build).
include(UnityPackages)
