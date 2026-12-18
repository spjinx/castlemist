# Every opt-in switch a test reads is one the gate runner clears (review W1 L3): an inherited
# GW2_WEAPON_ANALYSIS=1 started an archive-wide read inside an ordinary Real Data gate run.
# A switch is a getenv("NAME") on the line of a SKIP_OPT_IN or the line before it. The runner's
# optional real-data inputs ($optionalDataVars) are the gate's to pass, not opt-in switches.
# The project's minimum: without it a `cmake -P` run leaves CMP0057 unset, and CMake 3.x
# then does not know the IN_LIST operator used below (review W1b).
cmake_minimum_required(VERSION 3.21)
if (NOT SRC)
    message(FATAL_ERROR "usage: cmake -DSRC=<source root> -P gate_opt_in_vars.cmake")
endif()

file(READ "${SRC}/tools/gate/run_gate.ps1" _gate)
foreach(_list optInVars optionalDataVars)
    string(REGEX MATCH "\\$${_list} = @\\([^)]*\\)" _block "${_gate}")
    if (NOT _block)
        message(FATAL_ERROR "OPT-IN FAIL: no \$${_list} list in tools/gate/run_gate.ps1")
    endif()
    string(REGEX MATCHALL "'[A-Z0-9_]+'" _names "${_block}")
    string(REPLACE "'" "" _names "${_names}")
    set(_${_list} ${_names})
endforeach()

file(GLOB _sources "${SRC}/tests/*.cpp")
set(_switches "")
set(_get "getenv\\(\"[A-Z0-9_]+\"\\)")
foreach(_f IN LISTS _sources)
    file(READ "${_f}" _text)
    # getenv("NAME") on the line of a SKIP_OPT_IN or the line before it.
    string(REGEX MATCHALL "${_get}[^\n]*\n?[^\n]*SKIP_OPT_IN\\(" _hits "${_text}")
    string(REGEX MATCHALL "${_get}" _gets "${_hits}")
    foreach(_g IN LISTS _gets)
        string(REGEX REPLACE "getenv\\(\"([A-Z0-9_]+)\"\\)" "\\1" _v "${_g}")
        list(APPEND _switches "${_v}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _switches)
if (NOT _switches)
    message(FATAL_ERROR "OPT-IN FAIL: found no getenv before a SKIP_OPT_IN in ${SRC}/tests")
endif()

set(_missing "")
foreach(_v IN LISTS _switches)
    if (NOT _v IN_LIST _optInVars AND NOT _v IN_LIST _optionalDataVars)
        list(APPEND _missing "${_v}")
    endif()
endforeach()
if (_missing)
    message(FATAL_ERROR "OPT-IN FAIL: tools/gate/run_gate.ps1 does not clear ${_missing} (add to \$optInVars)")
endif()
list(JOIN _switches ", " _shown)
message(STATUS "OPT-IN OK: the gate clears ${_shown}")
