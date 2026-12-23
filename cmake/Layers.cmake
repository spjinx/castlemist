# =============================================================================
# Layers.cmake -- how castlemist declares one layer of the stack.
#
# castlemist is a stack of small libraries, one per src/<layer>/ directory.
# Dependencies point downward only, and the include path spells out which layer
# you took a dependency on: a header is always included as
# "castlemist/<layer>/<file>.h".
#
# Each layer is built either as a DLL or as a static library, chosen once by
# CASTLEMIST_SHARED_LAYERS:
#
#   ON  (default for Debug / RelWithDebInfo)
#       One DLL per layer. Touching src/ui/ relinks ui.dll and nothing else,
#       which is the difference between a two-second and a thirty-second
#       iteration. Symbols are exported wholesale via WINDOWS_EXPORT_ALL_SYMBOLS,
#       so no __declspec(dllexport) annotations are needed anywhere in the code.
#
#   OFF (default for Release / MinSizeRel)
#       Everything is archived into one self-contained castlemist.exe with a
#       statically linked libstdc++/libgcc -- nothing to ship alongside it.
# =============================================================================

if (CASTLEMIST_SHARED_LAYERS)
    set(CASTLEMIST_LAYER_KIND SHARED)
else()
    set(CASTLEMIST_LAYER_KIND STATIC)
endif()

# -----------------------------------------------------------------------------
# castlemist_add_layer(<name> [STATIC] [DEPS <targets...>])
#
# Declares src/<name>/*.c(pp) as the layer `castlemist::<name>`.
#   PUBLIC  include/        -- so dependents can include castlemist/<name>/*.h
#   PRIVATE src/<name>/     -- so the layer can include its own "internal.h" or
#                              "detail/state.h" without leaking them upward
# -----------------------------------------------------------------------------
function(castlemist_add_layer name)
    cmake_parse_arguments(ARG "STATIC" "" "DEPS" ${ARGN})

    file(GLOB_RECURSE _srcs CONFIGURE_DEPENDS
        "${PROJECT_SOURCE_DIR}/src/${name}/*.cpp"
        "${PROJECT_SOURCE_DIR}/src/${name}/*.c")
    if (NOT _srcs)
        message(FATAL_ERROR "layer '${name}' has no sources under src/${name}")
    endif()

    # STATIC: a layer only the exe links, whose symbols would pass a DLL's 65535-export
    # limit under WINDOWS_EXPORT_ALL_SYMBOLS (the Slint shell's generated code does).
    set(_kind ${CASTLEMIST_LAYER_KIND})
    if (ARG_STATIC)
        set(_kind STATIC)
    endif()
    add_library(castlemist_${name} ${_kind} ${_srcs})
    target_include_directories(castlemist_${name}
        PUBLIC  "${PROJECT_SOURCE_DIR}/include"
        PRIVATE "${PROJECT_SOURCE_DIR}/src/${name}")
    target_link_libraries(castlemist_${name} PUBLIC ${ARG_DEPS})
    set_target_properties(castlemist_${name} PROPERTIES
        OUTPUT_NAME               "castlemist_${name}"
        WINDOWS_EXPORT_ALL_SYMBOLS ON
        FOLDER                    "castlemist")
    add_library(castlemist::${name} ALIAS castlemist_${name})
endfunction()

# -----------------------------------------------------------------------------
# castlemist_link_runtime(<target>)
#
# MinGW's libstdc++/libgcc/libwinpthread are not on a stock Windows PATH, and
# picking up a mismatched copy from some other toolchain kills the process at
# startup with 0xC0000139 (STATUS_ENTRYPOINT_NOT_FOUND) before a window ever
# appears. Two ways out, and the layer kind decides which:
#
#   static layers  -- link the runtime into the exe (-static ...)
#   shared layers  -- copy this compiler's own runtime DLLs next to the exe
# -----------------------------------------------------------------------------
function(castlemist_link_runtime target)
    if (NOT MINGW)
        return()
    endif()

    if (NOT CASTLEMIST_SHARED_LAYERS)
        target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++)
        return()
    endif()

    # One copy per DLL for the whole build, in a target every exe waits for. A
    # POST_BUILD copy on each exe made some forty links write the same three files
    # into bin/ at once, and a from-scratch parallel build died now and then with
    # "Error copying file (if different) ... No such file or directory".
    if (NOT TARGET castlemist_runtime_dlls)
        get_filename_component(_bindir "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(_copies "")
        foreach(_dll libstdc++-6 libgcc_s_seh-1 libwinpthread-1)
            if (EXISTS "${_bindir}/${_dll}.dll")
                add_custom_command(OUTPUT "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${_dll}.dll"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            "${_bindir}/${_dll}.dll" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${_dll}.dll"
                    DEPENDS "${_bindir}/${_dll}.dll"
                    COMMENT "runtime: ${_dll}.dll"
                    VERBATIM)
                list(APPEND _copies "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${_dll}.dll")
            endif()
        endforeach()
        add_custom_target(castlemist_runtime_dlls DEPENDS ${_copies})
    endif()
    add_dependencies(${target} castlemist_runtime_dlls)
endfunction()
