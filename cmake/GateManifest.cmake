# =============================================================================
# GateManifest.cmake -- what this configuration built, registered, left out and found.
#
# The verification gates (docs/testing.md, tools/gate/run_gate.ps1) read
# <build>/gate_config.json to report:
#
#   targets   every cm_test_* executable built, whether or not any CTest entry
#             runs it (castlemist_add_test), so an executable with no entry fails
#             the coverage check instead of dropping out of it; "exempt" names the
#             reason an executable is not a product test (the gate's own self-test);
#   harness   every CTest entry that runs a cm_test_* executable, with the
#             arguments it passes and the cases it deliberately repeats, so the
#             runner can check each entry wrote its report and that the entries of
#             one executable run each of its cases exactly once;
#   omitted   every group of tests this configuration did not register, and why
#             (no Blender 4.1+, no Python, tools off, no bgfx tree, ...);
#   inputs    the external tools and trees the tests were configured against.
#
# Calls record into global properties; castlemist_gate_write() at the end of the
# top-level CMakeLists.txt writes the file once every directory has been added.
# =============================================================================

# A JSON string literal of @p value.
function(_castlemist_gate_json out value)
    string(REPLACE "\\" "\\\\" value "${value}")
    string(REPLACE "\"" "\\\"" value "${value}")
    set(${out} "\"${value}\"" PARENT_SCOPE)
endfunction()

# A JSON array of the strings in the list @p values.
function(_castlemist_gate_json_list out)
    set(_items "")
    foreach(_v IN LISTS ARGN)
        _castlemist_gate_json(_j "${_v}")
        list(APPEND _items "${_j}")
    endforeach()
    list(JOIN _items ", " _items)
    set(${out} "[${_items}]" PARENT_SCOPE)
endfunction()

# castlemist_gate_target(<target> <exempt reason or "">)
function(castlemist_gate_target target exempt)
    _castlemist_gate_json(_e "${exempt}")
    set_property(GLOBAL APPEND PROPERTY CASTLEMIST_GATE_TARGETS
        "{\"target\": \"${target}\", \"exe\": \"$<TARGET_FILE:${target}>\", \"exempt\": ${_e}}")
endfunction()

# castlemist_gate_harness(<ctest name> <target> [ARGS <args...>] [REPEATS <group.name...>])
function(castlemist_gate_harness name target)
    cmake_parse_arguments(ARG "" "" "ARGS;REPEATS" ${ARGN})
    _castlemist_gate_json_list(_args ${ARG_ARGS})
    _castlemist_gate_json_list(_rep ${ARG_REPEATS})
    set_property(GLOBAL APPEND PROPERTY CASTLEMIST_GATE_HARNESS
        "{\"test\": \"${name}\", \"target\": \"${target}\", \"exe\": \"$<TARGET_FILE:${target}>\", \"args\": ${_args}, \"repeats\": ${_rep}}")
endfunction()

# castlemist_gate_omit(<what> <reason>)
function(castlemist_gate_omit what reason)
    string(REPLACE "\\" "/" reason "${reason}")
    string(REPLACE "\"" "'" reason "${reason}")
    set_property(GLOBAL APPEND PROPERTY CASTLEMIST_GATE_OMITTED
        "{\"what\": \"${what}\", \"reason\": \"${reason}\"}")
endfunction()

# castlemist_gate_input(<name> <value>)
function(castlemist_gate_input name value)
    string(REPLACE "\\" "/" value "${value}")
    string(REPLACE "\"" "'" value "${value}")
    set_property(GLOBAL APPEND PROPERTY CASTLEMIST_GATE_INPUTS "\"${name}\": \"${value}\"")
endfunction()

function(castlemist_gate_write)
    get_property(_t GLOBAL PROPERTY CASTLEMIST_GATE_TARGETS)
    get_property(_h GLOBAL PROPERTY CASTLEMIST_GATE_HARNESS)
    get_property(_o GLOBAL PROPERTY CASTLEMIST_GATE_OMITTED)
    get_property(_i GLOBAL PROPERTY CASTLEMIST_GATE_INPUTS)
    list(JOIN _t ",\n    " _t)
    list(JOIN _h ",\n    " _h)
    list(JOIN _o ",\n    " _o)
    list(JOIN _i ",\n    " _i)
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/gate_config.json" CONTENT
"{
  \"schema\": \"castlemist.gate-config/2\",
  \"build_type\": \"${CMAKE_BUILD_TYPE}\",
  \"inputs\": {
    ${_i}
  },
  \"targets\": [
    ${_t}
  ],
  \"harness\": [
    ${_h}
  ],
  \"omitted\": [
    ${_o}
  ]
}
")
endfunction()
