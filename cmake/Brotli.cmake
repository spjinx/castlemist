# =============================================================================
# Brotli.cmake -- the optional brotli decoder runtime.
#
# Chromium resource packs store some resources brotli-packed. castlemist links
# no brotli code: src/format/web_inflate.cpp loads libbrotlidec.dll at run time
# (like Guild Wars 2's Bink DLL) and says why a brotli resource is not shown
# when it is missing. Everything else builds and runs without it.
#
# The decoder is the brotli project's own (https://github.com/google/brotli,
# MIT licence). When this toolchain ships it (MSYS2:
# pacman -S mingw-w64-ucrt-x86_64-brotli puts libbrotlidec.dll and
# libbrotlicommon.dll in ucrt64/bin), castlemist_brotli_runtime(<target>)
# copies both DLLs and the licence next to the target's executable.
# CASTLEMIST_BROTLI_RUNTIME=OFF skips the copy.
# =============================================================================

option(CASTLEMIST_BROTLI_RUNTIME "Copy the toolchain's brotli decoder DLLs (MIT) next to the executables when present" ON)

set(CASTLEMIST_BROTLI_DIR "")
if (CASTLEMIST_BROTLI_RUNTIME AND WIN32)
    get_filename_component(_cm_brotli_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    if (EXISTS "${_cm_brotli_bin}/libbrotlidec.dll" AND EXISTS "${_cm_brotli_bin}/libbrotlicommon.dll")
        set(CASTLEMIST_BROTLI_DIR "${_cm_brotli_bin}")
        message(STATUS "castlemist: brotli decoder runtime from ${CASTLEMIST_BROTLI_DIR}")
    else()
        message(STATUS "castlemist: no brotli decoder runtime beside the compiler; brotli resources will say so")
    endif()
endif()

function(castlemist_brotli_runtime target)
    if (NOT CASTLEMIST_BROTLI_DIR)
        return()
    endif()
    set(_lic "")
    get_filename_component(_prefix "${CASTLEMIST_BROTLI_DIR}" DIRECTORY)
    if (EXISTS "${_prefix}/share/licenses/brotli/LICENSE")
        set(_lic "${_prefix}/share/licenses/brotli/LICENSE")
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CASTLEMIST_BROTLI_DIR}/libbrotlidec.dll" "${CASTLEMIST_BROTLI_DIR}/libbrotlicommon.dll"
                "$<TARGET_FILE_DIR:${target}>"
        COMMENT "runtime: libbrotlidec.dll (optional, MIT)")
    if (_lic)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target}>/licenses/brotli"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lic}" "$<TARGET_FILE_DIR:${target}>/licenses/brotli/LICENSE"
            VERBATIM)
    endif()
endfunction()
