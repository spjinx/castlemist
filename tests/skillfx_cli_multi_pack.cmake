# R5 review (2026-12-04): gw2dat_cli --packs-dir places packs by cntc_manifest.json's fileIds, not their base
# ids. The fixture (cm_test_skillfx cli_multi_pack_fixture) has four packs whose base-id order differs from
# their fileId order, one an empty slot; each skill's external ref must reach the effect in the pack the dat
# order names (41258 -> EEEEE.q0001, 40635 -> EEEEE.p0001).
# Usage: cmake -DCLI=<gw2dat_cli> -DDIR=<fixture dir> -P skillfx_cli_multi_pack.cmake
if(NOT CLI OR NOT DIR)
    message(FATAL_ERROR "pass -DCLI=<gw2dat_cli> -DDIR=<fixture dir>")
endif()
set(out "${DIR}/multi_pack_out")
file(REMOVE_RECURSE "${out}")
execute_process(COMMAND "${CLI}" skillfx-export --packs-dir "${DIR}/packs_multi" --seed 41258,40635 --pairings off
                        --out "${out}"
                RESULT_VARIABLE rc OUTPUT_VARIABLE o ERROR_VARIABLE e)
if(NOT rc EQUAL 0 OR NOT o MATCHES "\"ok\":true")
    message(FATAL_ERROR "skillfx-export --packs-dir packs_multi\nexit ${rc}\n${o}\n${e}")
endif()
foreach(pair "41258;EEEEE.q0001;EEEEE.p0001" "40635;EEEEE.p0001;EEEEE.q0001")
    list(GET pair 0 skill)
    list(GET pair 1 want)
    list(GET pair 2 other)
    file(GLOB f "${out}/skills/${skill}-*/skill.json")
    if(NOT f)
        message(FATAL_ERROR "no skill.json for ${skill} under ${out}/skills")
    endif()
    file(READ "${f}" c)
    if(NOT c MATCHES "\"codename\": \"${want}\"")
        message(FATAL_ERROR "skill ${skill}: its external ref should reach ${want}:\n${c}")
    endif()
    if(c MATCHES "\"codename\": \"${other}\"")
        message(FATAL_ERROR "skill ${skill}: reached ${other}, another pack's effect:\n${c}")
    endif()
endforeach()
message(STATUS "skillfx --packs-dir: cross-pack refs follow cntc_manifest.json's fileIds, empty slot kept")
