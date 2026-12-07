# character-assemble mode validation (R3): every invalid flag combination is refused with exit
# code 1 and its own message before the dat is opened, and a valid one only then fails on the
# missing dat. A synthetic manifest, a dat path that does not exist, --no-look (the saved-look
# store is never read) and an --index that does not exist (no index DB is opened).
#
#     cmake -DCLI=<gw2dat_cli> -DDIR=<scratch dir> -P character_assemble_modes.cmake
if (NOT CLI OR NOT DIR)
    message(FATAL_ERROR "usage: cmake -DCLI=<gw2dat_cli> -DDIR=<dir> -P character_assemble_modes.cmake")
endif()
file(REMOVE_RECURSE "${DIR}")
file(MAKE_DIRECTORY "${DIR}")
set(_manifest "${DIR}/manifest.json")
file(WRITE "${_manifest}" [=[{"version": 1, "name": "Mode Test", "race": "Human", "gender": "Female",
 "profession": "Guardian", "level": 80, "tab": {"id": 1, "name": "T"}, "pieces": []}]=])
set(_base character-assemble --manifest "${_manifest}" --dat "${DIR}/no-such.dat" --out "${DIR}/out.glb"
          --no-look --index "${DIR}/no-such.db")
set(_failures "")

# case <name> <expected message part> <must not contain> <flags...>
function(check_case name want unwanted)
    execute_process(COMMAND "${CLI}" ${_base} ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err
                    TIMEOUT 60)
    set(ok TRUE)
    if (NOT rc EQUAL 1)
        set(ok FALSE)
    endif()
    string(FIND "${out}" "${want}" at)
    if (at EQUAL -1)
        set(ok FALSE)
    endif()
    if (NOT unwanted STREQUAL "")
        string(FIND "${out}" "${unwanted}" bad)
        if (NOT bad EQUAL -1)
            set(ok FALSE)
        endif()
    endif()
    string(STRIP "${out}" out)
    if (ok)
        message(STATUS "MODE ok   ${name}: exit ${rc} ${out}")
    else()
        message(STATUS "MODE FAIL ${name}: exit ${rc} ${out} ${err} (want \"${want}\")")
        set(_failures "${_failures} ${name}" PARENT_SCOPE)
    endif()
endfunction()

check_case(separate_animations "--animations needs --combined" "no-such.dat" --animations)
check_case(separate_locomotion "--animations needs --combined" "no-such.dat" --clips locomotion)
check_case(identity_without_research "--record-identity needs --research" "no-such.dat" --combined --record-identity)
check_case(empty_clip_prefixes "--clips wants" "no-such.dat" --combined --animations --clips ",")
check_case(bad_weapons "--weapons must be" "no-such.dat" --research --weapons sideways)
# R6 BR3: the research pair is named from the stem; only a .glb may take it.
check_case(research_not_glb "--out must end in .glb" "no-such.dat" --research --out "${DIR}/out.bin")
# Valid combinations get past validation and only then stop at the missing dat.
check_case(research_locomotion_valid "no-such.dat" "" --research --animations --clips locomotion)
check_case(research_all_valid "no-such.dat" "" --research --animations --record-identity)
# Q35: a physique with animations is exported best-effort with a warning, not refused (T05-F01).
check_case(research_physique_animations_valid "no-such.dat" "T05-F01" --research --animations --physique 0 --clips locomotion)
check_case(combined_valid "no-such.dat" "" --combined)

if (_failures)
    message(FATAL_ERROR "MODES FAIL:${_failures}")
endif()
message(STATUS "MODES OK")
