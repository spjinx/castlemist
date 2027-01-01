# =============================================================================
# Slint.cmake -- fetches Slint, the toolkit of the browser shell (src/shell/).
#
# Included only when the shell is built (CASTLEMIST_SLINT_SHELL resolved to on:
# CMakeLists.txt) or the prototype's CASTLEMIST_PROTO_SLINT is ON. Otherwise
# nothing here runs, the build needs no Rust and castlemist.exe is the classic
# window alone. Included without Rust, it stops the configure with what to install.
#
# Slint is pinned to a release and fetched into this build tree (_deps/), never
# into the shared external/ directory. Its C++ API compiles a Rust core through
# Corrosion, so configuring needs:
#
#   - cargo and rustc on PATH (rustup, stable >= 1.95; %USERPROFILE%\.cargo\bin);
#   - the Rust target that matches this MinGW toolchain:
#         rustup target add x86_64-pc-windows-gnu
#   - the network, the first time: the Slint source archive (GitHub) and its
#     crates (crates.io; cargo caches them under %USERPROFILE%\.cargo).
#     -DFETCHCONTENT_SOURCE_DIR_SLINT=<an unpacked slint-1.19.1> skips the archive.
#
# Licence: Slint is GPL-3.0-only OR the Slint Royalty-free Desktop, Mobile and
# Web Applications License 2.0 OR a commercial licence. Castlemist is a desktop
# application and uses the royalty-free licence. Its attribution requirement is
# met by Help > About castlemist, which shows Slint's AboutSlint element; the
# licence texts are copied beside the program (bin/licenses/slint/).
# =============================================================================

include_guard(GLOBAL)
include(FetchContent)

include(RustProbe)

set(CASTLEMIST_SLINT_VERSION 1.19.1)
set(CASTLEMIST_SLINT_SHA256 9c921f375de12fcf8647ddf076cf13af579b5cff61db5800e378cbedea9bff19)

# Say what is missing in one message, before Corrosion fails with a longer one.
castlemist_probe_rust(_cm_rust_ok _cm_rust_why)
if (NOT _cm_rust_ok)
    message(FATAL_ERROR
        "Slint (the browser shell's toolkit) needs Rust: ${_cm_rust_why}\n"
        "Or configure with -DCASTLEMIST_SLINT_SHELL=OFF (or AUTO) to build the classic window only.")
endif()
if (MINGW)
    # The C++ side is MinGW-w64 GCC, so the Rust core must be built for the GNU ABI
    # as well (Corrosion would otherwise pick the host's, MSVC).
    if (NOT Rust_CARGO_TARGET)
        set(Rust_CARGO_TARGET "${CASTLEMIST_SLINT_RUST_TARGET}" CACHE STRING "Rust target for Slint" FORCE)
    endif()
endif()
execute_process(COMMAND "${CASTLEMIST_RUSTC}" --version OUTPUT_VARIABLE _cm_rustc_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
message(STATUS "Slint ${CASTLEMIST_SLINT_VERSION} for the browser shell; ${_cm_rustc_version}; Rust target ${Rust_CARGO_TARGET}")

# Feature selection, set as normal variables before Slint's option() calls.
# FemtoVG (OpenGL) and the software renderer are pure Rust. Skia is off: it
# needs clang and a prebuilt or from-source Skia for the GNU target.
set(_cm_saved_shared_libs "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS ON)                   # slint_cpp.dll next to the exe
set(SLINT_FEATURE_INTERPRETER OFF)          # .slint is compiled to C++ ahead of time
set(SLINT_FEATURE_RENDERER_FEMTOVG ON)
set(SLINT_FEATURE_RENDERER_SOFTWARE ON)
set(SLINT_FEATURE_RENDERER_SKIA OFF)
set(SLINT_FEATURE_BACKEND_WINIT ON)
set(SLINT_FEATURE_ACCESSIBILITY ON)         # AccessKit -> UI Automation
set(SLINT_FEATURE_SYSTEM_TRAY OFF)
set(SLINT_FEATURE_TESTING OFF)

FetchContent_Declare(Slint
    URL      https://github.com/slint-ui/slint/archive/refs/tags/v${CASTLEMIST_SLINT_VERSION}.tar.gz
    URL_HASH SHA256=${CASTLEMIST_SLINT_SHA256}
    SOURCE_SUBDIR api/cpp
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(Slint)
set(BUILD_SHARED_LIBS "${_cm_saved_shared_libs}")

# The optimized slint_cpp.dll is built the way Slint builds its own downloads:
# as one piece over all its Rust libraries. That leaves out what nobody calls.
# Cargo's debug profile, and so the Debug build, is not changed by this.
corrosion_set_env_vars(slint_cpp CARGO_PROFILE_RELEASE_LTO=fat CARGO_PROFILE_RELEASE_CODEGEN_UNITS=1)

# -----------------------------------------------------------------------------
# castlemist_slint_runtime(<target>)
#
# slint_cpp.dll beside the target's exe (bin/), like the layer DLLs, and Slint's
# licence texts in bin/licenses/slint/, with those of the Rust libraries built into
# it: licences/rust_crates.py writes that file, again after a new Slint version.
# -----------------------------------------------------------------------------
function(castlemist_slint_runtime target)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:slint_cpp-shared> $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:${target}>/licenses/slint
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${slint_SOURCE_DIR}/LICENSES" $<TARGET_FILE_DIR:${target}>/licenses/slint
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${slint_SOURCE_DIR}/LICENSE.md" $<TARGET_FILE_DIR:${target}>/licenses/slint/LICENSE.md
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/licences/rust-crates.txt" $<TARGET_FILE_DIR:${target}>/licenses/slint/rust-crates.txt
        COMMENT "runtime: slint_cpp.dll and Slint's licence texts")
endfunction()
