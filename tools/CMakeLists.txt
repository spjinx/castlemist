# =============================================================================
# tools/ -- standalone utilities that share castlemist's format layers
#
# Everything here is a command-line program: it dumps, converts or probes, and
# writes into dumps/. None of it is needed to run castlemist itself, so the
# whole directory can be switched off with -DCASTLEMIST_BUILD_TOOLS=OFF.
#
# The tools that are not built here -- the python scripts under shaders/, strs/
# and structs/, the in-process probes under hook/, the offline host and server
# research under host/ and emu/ -- have their own instructions in tools/README.md.
# =============================================================================

# -----------------------------------------------------------------------------
# castlemist_add_tool(<name> SOURCES <files...> [DEPS <targets...>] [WIN32])
# -----------------------------------------------------------------------------
function(castlemist_add_tool name)
    cmake_parse_arguments(ARG "WIN32" "" "SOURCES;DEPS" ${ARGN})

    if (ARG_WIN32)
        add_executable(${name} WIN32 ${ARG_SOURCES})
    else()
        add_executable(${name} ${ARG_SOURCES})
    endif()
    target_link_libraries(${name} PRIVATE ${ARG_DEPS})
    castlemist_link_runtime(${name})
    set_target_properties(${name} PROPERTIES FOLDER "castlemist/tools")
endfunction()

# -----------------------------------------------------------------------------
# castlemist_utf8_program(<name>) -- arguments and file names as UTF-8, by a manifest
# (tools/manifest). windres runs in the .rc's folder on a bare file name, for the reason in
# cmake/Resources.cmake. Without windres the program builds, and takes ANSI names only.
# -----------------------------------------------------------------------------
if (WIN32 AND CASTLEMIST_RC)
    set(CASTLEMIST_UTF8_OBJ "${CMAKE_CURRENT_BINARY_DIR}/utf8_manifest.obj")
    add_custom_command(
        OUTPUT  "${CASTLEMIST_UTF8_OBJ}"
        COMMAND "${CASTLEMIST_RC}" -O coff -i utf8.rc -o "${CASTLEMIST_UTF8_OBJ}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/manifest"
        DEPENDS manifest/utf8.rc manifest/utf8.manifest
        COMMENT "Compiling the UTF-8 manifest of the tools"
        VERBATIM)
    add_custom_target(castlemist_utf8_manifest DEPENDS "${CASTLEMIST_UTF8_OBJ}")
    set_source_files_properties("${CASTLEMIST_UTF8_OBJ}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
endif()

function(castlemist_utf8_program name)
    if (CASTLEMIST_UTF8_OBJ)
        target_sources(${name} PRIVATE "${CASTLEMIST_UTF8_OBJ}")
        add_dependencies(${name} castlemist_utf8_manifest)
    endif()
endfunction()

# The window layer's tests read and write names as castlemist.exe does (src/app/castlemist.manifest).
if (TARGET cm_test_ui)
    castlemist_utf8_program(cm_test_ui)
endif()

# -----------------------------------------------------------------------------
# gw2index -- builds dumps/index/gw2_index.db from a Gw2.dat
#
# Multithreaded and resumable: a full index is a few hundred thousand entries
# and every one has to be decompressed far enough to learn its real type, so a
# cold run takes a while and must survive being interrupted.
# -----------------------------------------------------------------------------
castlemist_add_tool(gw2index
    SOURCES gw2index/gw2index.cpp
    # extract: the clue reader (read_index_clues) the build fills the clue tables with.
    DEPS    castlemist::db castlemist::extract shell32)   # shell32: CommandLineToArgvW (UTF-8 --out, T09b-F12)
castlemist_utf8_program(gw2index)

# -----------------------------------------------------------------------------
# gw2dat_cli -- extract, decompress, decode and re-compress single entries
#
# The scriptable half of castlemist, and what the MCP servers under mcp/ shell
# out to.
# -----------------------------------------------------------------------------
castlemist_add_tool(gw2dat_cli
    SOURCES gw2dat_cli/main.cpp
    DEPS    castlemist::native castlemist::character castlemist::ripper castlemist::db castlemist::world castlemist::npc castlemist::armor castlemist::skillfx castlemist::fxsim castlemist::render castlemist::ui castlemist::addon ext::json ext::stb shell32)
castlemist_utf8_program(gw2dat_cli)
# main.cpp's object passed COFF's 65535 sections (71525 on 2026-11-08): without big-obj the section indices
# wrap and the link fails with "undefined reference to .refptr.std::runtime_error::~runtime_error".
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(gw2dat_cli PRIVATE -Wa,-mbig-obj)
endif()

# -----------------------------------------------------------------------------
# world_measure_terrain / world_measure_materials -- the measurement programs
# behind docs/research/gw2-world-frame.md §3 and §4 (numbers only, printed).
# Off by default: they are evidence for the research note, not tools anyone
# runs day to day. See tools/world/README.md.
# -----------------------------------------------------------------------------
option(CASTLEMIST_WORLD_MEASURE "Build the world research measurement programs (tools/world)" OFF)
if (CASTLEMIST_WORLD_MEASURE)
    castlemist_add_tool(world_measure_terrain
        SOURCES world/measure_terrain.cpp
        DEPS    castlemist::world castlemist::native ext::json)
    castlemist_add_tool(world_measure_materials
        SOURCES world/measure_materials.cpp
        DEPS    castlemist::world castlemist::extract castlemist::native ext::json)
endif()

# -----------------------------------------------------------------------------
# The two prototype viewers the renderer was developed against. They predate
# src/render and are kept because they are small enough to bisect a rendering
# question in, which the full application is not.
#
#   gw2viewer     a model and texture viewer with hand-written HLSL
#   gw2gsviewer   the same, but driving the game's own DXBC shaders
# -----------------------------------------------------------------------------
castlemist_add_tool(gw2viewer   WIN32
    SOURCES viewer/gw2viewer.cpp
    DEPS    castlemist::native ext::json ext::stb d3d11 dxgi d3dcompiler dxguid)

castlemist_add_tool(gw2gsviewer WIN32
    SOURCES viewer/gw2gsviewer.cpp
    DEPS    castlemist::native ext::json ext::stb d3d11 dxgi d3dcompiler dxguid)

# -----------------------------------------------------------------------------
# gw2bgfx -- the 1:1 renderer.
#
# The two viewers above translate GW2's render data into hand-written Direct3D
# 11 calls. This one does not translate: it links the same bgfx the client
# links (external/bgfx, pinned -- see cmake/Bgfx.cmake) and hands bgfx the
# client's own bytes. AMAT shader blobs go to bgfx::createShader unmodified,
# effect renderState words go into bgfx::setState, GrFvf-derived layouts are
# bgfx::VertexLayout, and vertex buffers upload without repacking because the
# client's own BgfxBuffer.cpp:755 assert guarantees the on-disk stride already
# equals the GPU stride.
#
# Everything under gw2bgfx/ is a transcription of decompiled client code with
# the source address and Perforce line in the comment. selftest checks those
# transcriptions against values read out of the binary and out of real archive
# content -- run it after touching any of them.
# -----------------------------------------------------------------------------
if (CASTLEMIST_HAVE_BGFX)
    # gw2bgfx_core itself is declared in the top-level CMakeLists now: the app's
    # "Game 1:1" surface (src/render/gw2bgfx_view.cpp) links it too, so it has
    # to exist whether or not tools are being built.

    castlemist_add_tool(gw2bgfx_selftest
        SOURCES viewer/gw2bgfx/selftest.cpp
        DEPS    gw2bgfx_core castlemist::native)

    # gw2bgfx_probe -- runs the faithful path over a real model and reports what
    # the client would do, without rendering. Checks the two things that have
    # definite right answers: the vertex-stride identity and whether each
    # material's effect was found by its own token or by the fallback.
    castlemist_add_tool(gw2bgfx_probe
        SOURCES viewer/gw2bgfx/probe.cpp
        DEPS    gw2bgfx_core castlemist::native castlemist::extract ext::json)

    # gw2bgfx_viewer -- the renderer itself.
    castlemist_add_tool(gw2bgfx_viewer
        SOURCES viewer/gw2bgfx/viewer.cpp
        DEPS    gw2bgfx_core castlemist::native castlemist::extract ext::json)

    if (CASTLEMIST_BUILD_TESTS)
        add_test(NAME gw2bgfx_selftest COMMAND gw2bgfx_selftest)
    endif()
endif()

# -----------------------------------------------------------------------------
# gw2sweep -- the real game file through every reader and the .glb exports, one
# line per entry. Off by default: a check before a release, run by
# tools/sweep/sweep.py, not a tool anyone needs day to day.
# -----------------------------------------------------------------------------
option(CASTLEMIST_SWEEP "Build the whole-archive check (tools/sweep)" OFF)
if (CASTLEMIST_SWEEP)
    castlemist_add_tool(gw2sweep
        SOURCES sweep/gw2sweep.cpp
        DEPS    castlemist::armor castlemist::npc castlemist::ripper castlemist::world castlemist::exportgltf
                castlemist::extract castlemist::media castlemist::db castlemist::native ext::json psapi)
    target_compile_options(gw2sweep PRIVATE -Wa,-mbig-obj)
endif()
