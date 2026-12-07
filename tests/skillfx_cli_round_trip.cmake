# R3 review (2026-12-04): gw2dat_cli evtc-pairs --out and skillfx-export end to end, with no Gw2.dat and no
# network: --packs-dir reads the synthetic content pack and arcdps log cm_test_skillfx writes
# (cli_round_trip_fixture). evtc-pairs writes the stored table; an export applied from the raw logs must
# equal one applied from that table, and the two validate runs must report the same (the provenance tag and
# the report's origin, "arcdps" vs "pairings-file", are the one intended difference).
# Usage: cmake -DCLI=<gw2dat_cli> -DDIR=<fixture dir> -P skillfx_cli_round_trip.cmake
if(NOT CLI OR NOT DIR)
    message(FATAL_ERROR "pass -DCLI=<gw2dat_cli> -DDIR=<fixture dir>")
endif()
set(rt "${DIR}/round_trip")
file(REMOVE_RECURSE "${rt}")
set(common --packs-dir "${DIR}/packs" --seed 41258,40635)

function(run_cli out_var)
    execute_process(COMMAND "${CLI}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0 OR NOT out MATCHES "\"ok\":true")
        message(FATAL_ERROR "gw2dat_cli ${ARGN}\nexit ${rc}\n${out}\n${err}")
    endif()
    set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

function(expect_match text regex what)
    if(NOT text MATCHES "${regex}")
        message(FATAL_ERROR "${what}: no match for ${regex} in\n${text}")
    endif()
endfunction()

# Sets ${out_var} to "" when trees `a` and `b` hold the same files with the same bytes (b's "pairings-file"
# read as "arcdps"), else to the first difference.
function(tree_diff out_var a b)
    file(GLOB_RECURSE fa RELATIVE "${a}" "${a}/*")
    file(GLOB_RECURSE fb RELATIVE "${b}" "${b}/*")
    list(SORT fa)
    list(SORT fb)
    if(NOT fa STREQUAL fb)
        set(${out_var} "file lists differ:\n  ${fa}\n  ${fb}" PARENT_SCOPE)
        return()
    endif()
    foreach(f IN LISTS fa)
        file(READ "${a}/${f}" ca)
        file(READ "${b}/${f}" cb)
        string(REPLACE "\"pairings-file\"" "\"arcdps\"" cb "${cb}")
        if(NOT ca STREQUAL cb)
            set(${out_var} "${f} differs:\n${ca}\n---\n${cb}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    set(${out_var} "" PARENT_SCOPE)
endfunction()

# 1. The stored table, as the real command writes it.
run_cli(o evtc-pairs ${common} --logs "${DIR}/logs" --out "${rt}/table.json")
expect_match("${o}" "\"observed_effects\":4" "evtc-pairs --out")
expect_match("${o}" "\"pairs\":2" "evtc-pairs --out")
file(READ "${rt}/table.json" table)
expect_match("${table}" "\"observed_effects\": \\[" "table.json")

# 2. Exports: native only, applied from the logs, applied from the table; validate from each.
run_cli(o skillfx-export ${common} --pairings off --out "${rt}/off")
run_cli(o skillfx-export ${common} --pairings apply --logs "${DIR}/logs" --out "${rt}/apply_logs")
run_cli(o skillfx-export ${common} --pairings apply --pairings-file "${rt}/table.json" --out "${rt}/apply_table")
run_cli(o skillfx-export ${common} --pairings validate --logs "${DIR}/logs" --out "${rt}/validate_logs")
run_cli(o skillfx-export ${common} --pairings validate --pairings-file "${rt}/table.json" --out "${rt}/validate_table")
expect_match("${o}" "\"pairings_report\":{\"path\"" "skillfx-export --pairings validate")

# 3. Logs and table agree.
tree_diff(d "${rt}/apply_logs" "${rt}/apply_table")
if(d)
    message(FATAL_ERROR "apply: raw logs vs stored table: ${d}")
endif()
tree_diff(d "${rt}/validate_logs" "${rt}/validate_table")
if(d)
    message(FATAL_ERROR "validate: raw logs vs stored table: ${d}")
endif()

# 4. The comparison has teeth: applying changes the export, the table run is tagged, and the report saw
# the unpaired GUIDs through the table's observed set.
tree_diff(d "${rt}/off" "${rt}/apply_logs")
if(NOT d)
    message(FATAL_ERROR "apply exported exactly what off did: the pairings were not applied")
endif()
file(GLOB_RECURSE skill_files "${rt}/apply_table/skills/*/skill.json")
set(tagged FALSE)
foreach(f IN LISTS skill_files)
    file(READ "${f}" c)
    if(c MATCHES "\"pairings-file\"")
        set(tagged TRUE)
    endif()
endforeach()
if(NOT tagged)
    message(FATAL_ERROR "no effect of the table export has provenance \"pairings-file\"")
endif()
file(READ "${rt}/validate_table/pairings_report.json" report)
expect_match("${report}" "\"log_effects_complete\": true" "pairings_report.json (table)")
expect_match("${report}" "\"unpaired_log_effects\": 2" "pairings_report.json (table)")
expect_match("${report}" "\"agrees\": 1" "pairings_report.json (table)")
expect_match("${report}" "\"origin\": \"pairings-file\"" "pairings_report.json (table)")
message(STATUS "skillfx CLI round trip: evtc-pairs --out, apply and validate agree between raw logs and the stored table")
