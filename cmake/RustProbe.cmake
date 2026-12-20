# =============================================================================
# RustProbe.cmake -- can this machine build Slint's Rust core?
#
# castlemist_probe_rust(<ok_var> <why_var>)
#   Sets <ok_var> TRUE when cargo and rustc are on PATH and, with MinGW, rustc
#   has the GNU target this toolchain links against. Otherwise FALSE, with
#   <why_var> saying what is missing and how to get it. Never fails: the caller
#   decides (CMakeLists.txt, CASTLEMIST_SLINT_SHELL; cmake/Slint.cmake).
#   Also sets CASTLEMIST_CARGO, CASTLEMIST_RUSTC (cache) and
#   CASTLEMIST_SLINT_RUST_TARGET.
# =============================================================================

include_guard(GLOBAL)

set(CASTLEMIST_SLINT_RUST_TARGET "x86_64-pc-windows-gnu")

function(castlemist_probe_rust ok_var why_var)
    find_program(CASTLEMIST_CARGO cargo)
    find_program(CASTLEMIST_RUSTC rustc)
    if (NOT CASTLEMIST_CARGO OR NOT CASTLEMIST_RUSTC)
        string(CONCAT why
            "cargo and rustc were not found on PATH. Install rustup (https://rustup.rs), run "
            "`rustup target add ${CASTLEMIST_SLINT_RUST_TARGET}` and put %USERPROFILE%\\.cargo\\bin on PATH.")
        set(${ok_var} FALSE PARENT_SCOPE)
        set(${why_var} "${why}" PARENT_SCOPE)
        return()
    endif()
    if (MINGW)
        execute_process(COMMAND "${CASTLEMIST_RUSTC}" --print target-libdir --target ${CASTLEMIST_SLINT_RUST_TARGET}
                        OUTPUT_VARIABLE libdir OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET
                        RESULT_VARIABLE rc)
        if (NOT rc EQUAL 0 OR NOT EXISTS "${libdir}")
            string(CONCAT why
                "rustc has no ${CASTLEMIST_SLINT_RUST_TARGET} target (this toolchain is MinGW-w64 GCC): "
                "rustup target add ${CASTLEMIST_SLINT_RUST_TARGET}")
            set(${ok_var} FALSE PARENT_SCOPE)
            set(${why_var} "${why}" PARENT_SCOPE)
            return()
        endif()
    endif()
    set(${ok_var} TRUE PARENT_SCOPE)
    set(${why_var} "" PARENT_SCOPE)
endfunction()
