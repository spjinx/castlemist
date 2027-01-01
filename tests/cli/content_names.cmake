# Check content's argument validation and bounded word-list reader without a dat file.
if (NOT CLI OR NOT DIR)
    message(FATAL_ERROR "usage: cmake -DCLI=<gw2dat_cli> -DDIR=<dir> -P content_names.cmake")
endif()

function(check_error want)
    execute_process(COMMAND "${CLI}" content ${ARGN}
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
    if (NOT rc STREQUAL "1")
        message(FATAL_ERROR "Expected exit 1, got ${rc}. ${out} ${err}")
    endif()
    string(JSON message ERROR_VARIABLE parse_error GET "${out}" error)
    if (parse_error OR NOT message STREQUAL want)
        message(FATAL_ERROR "Expected '${want}', got '${out}'. ${err}")
    endif()
endfunction()

file(MAKE_DIRECTORY "${DIR}")
set(verify --namespaces --verify-names)
check_error("content requires --namespaces, --objects or --fields" --verify-names)
check_error("content takes one of --namespaces, --objects and --fields" --namespaces --objects)
check_error("--verify-names and --max-name-attempts go with --namespaces" --objects --verify-names)
check_error("--verify-names and --max-name-attempts go with --namespaces" --objects --max-name-attempts 5)
check_error("--type, --name, --folder, --proven, --limit and --guess-names go with --objects (--type and --limit with --fields too)"
            --namespaces --type 35)
check_error("--type, --name, --folder, --proven, --limit and --guess-names go with --objects (--type and --limit with --fields too)"
            --namespaces --guess-names)
check_error("name source options require --guess-names" --objects --name-source devtools)
check_error("name source options require --guess-names" --objects --literal-words)
check_error("--name-source must be combined, schema, name-guess, devtools, strings or word-list"
            --objects --guess-names --name-source unknown)
check_error("missing required argument --dat" --objects --type 35 --name sword --folder Item --proven --limit 5)
check_error("missing required argument --dat" --objects --guess-names --name-source devtools --no-known-names)
check_error("name source options require --verify-names" --namespaces --literal-words)
check_error("name source options require --verify-names" --namespaces --no-known-names)
check_error("--name-source must be combined, schema, name-guess, devtools, strings or word-list"
            ${verify} --name-source unknown)
check_error("missing required argument --dat" ${verify} --name-source devtools)
check_error("--name-source word-list requires --word-list" ${verify} --name-source word-list)
check_error("--word-list requires --name-source combined or word-list"
            ${verify} --name-source schema --word-list "${DIR}/absent.txt")
check_error("--max-name-attempts must be between 1 and 32000000"
            ${verify} --max-name-attempts 0)
check_error("--max-name-attempts must be between 1 and 32000000"
            ${verify} --max-name-attempts 32000001)
check_error("cannot open --word-list" ${verify} --word-list "${DIR}/absent.txt")

string(REPEAT "a" 128 max_label)
string(REPEAT "x\n" 99999 prefix)
file(WRITE "${DIR}/max.txt" "${prefix}${max_label}\n")
file(WRITE "${DIR}/unterminated.txt" "${max_label}")
file(WRITE "${DIR}/long.txt" "${max_label}a\n")
file(WRITE "${DIR}/too_many.txt" "${prefix}x\nx")
check_error("missing required argument --dat" ${verify} --word-list "${DIR}/max.txt")
check_error("missing required argument --dat" ${verify} --word-list "${DIR}/unterminated.txt")
check_error("--word-list contains an unreadable or overlong line" ${verify} --word-list "${DIR}/long.txt")
check_error("--word-list exceeds 100,000 lines" ${verify} --word-list "${DIR}/too_many.txt")
