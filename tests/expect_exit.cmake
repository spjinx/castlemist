# =============================================================================
# expect_exit.cmake -- run a program and check its exit code as well as its output.
#
#   cmake -DEXPECT_EXIT=<code> -DLOG=<file> -P expect_exit.cmake -- <program> [args...]
#
# CTest's PASS_REGULAR_EXPRESSION ignores the exit code, so a program that printed
# the expected text and then exited with the wrong code would pass. Through this
# script (tests/CMakeLists.txt, castlemist_add_checked_test) the program's output is
# passed on only when it exits with EXPECT_EXIT; the test's own regexes then check
# it. Any other exit code withholds the output (it is written to LOG instead) and
# prints "EXIT MISMATCH", so no success regex can match and the test fails.
# =============================================================================

if (NOT DEFINED EXPECT_EXIT OR NOT DEFINED LOG)
    message(FATAL_ERROR "EXIT MISMATCH: expect_exit.cmake needs -DEXPECT_EXIT=<code> and -DLOG=<file>")
endif()

set(_cmd "")
set(_after FALSE)
math(EXPR _last "${CMAKE_ARGC} - 1")
foreach(_i RANGE 0 ${_last})
    if (_after)
        list(APPEND _cmd "${CMAKE_ARGV${_i}}")
    elseif ("${CMAKE_ARGV${_i}}" STREQUAL "--")
        set(_after TRUE)
    endif()
endforeach()
if (NOT _cmd)
    message(FATAL_ERROR "EXIT MISMATCH: no program after --")
endif()

execute_process(COMMAND ${_cmd} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)

if ("${_rc}" STREQUAL "${EXPECT_EXIT}")
    message("${_out}")
    message("EXIT ${_rc} as expected")
else()
    get_filename_component(_dir "${LOG}" DIRECTORY)
    file(MAKE_DIRECTORY "${_dir}")
    file(WRITE "${LOG}" "${_out}")
    message(FATAL_ERROR "EXIT MISMATCH: expected ${EXPECT_EXIT}, got ${_rc}; the output is withheld so no "
                        "success pattern can match it, and is in ${LOG}")
endif()
