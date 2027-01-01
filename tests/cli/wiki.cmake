# gw2dat_cli wiki with recorded answers (CASTLEMIST_WIKI_ANSWERS): nothing goes online.
#   cmake -DCLI=<gw2dat_cli> -DANSWERS=<tests/data/wiki/answers.json> -P wiki.cmake
set(ENV{CASTLEMIST_WIKI_ANSWERS} "${ANSWERS}")
set(_bad 0)

# run(<exit code> <text the output has> args...)
function(run code text)
    execute_process(COMMAND "${CLI}" wiki ${ARGN} RESULT_VARIABLE got OUTPUT_VARIABLE out ERROR_VARIABLE err)
    string(FIND "${out}${err}" "${text}" at)
    if (NOT got STREQUAL "${code}" OR at EQUAL -1)
        message("wiki ${ARGN}: exit ${got}, not ${code} with \"${text}\"\n${out}${err}")
        set(_bad 1 PARENT_SCOPE)
    endif()
endfunction()

run(0 "Test Greatsword\thttps://wiki.guildwars2.com/wiki/Test_Greatsword" --kind item --id 30703)
run(0 "The wiki has no page for it." --kind skin --id 30703)
run(0 "The wiki has no page for it." --kind item --id 5)
run(0 "https://wiki.guildwars2.com/wiki/Who%3F_%26_Why" --kind book --name "Who? & Why")
run(0 "Test Greatsword" --kind recipe --item 30703)
run(1 "--name" --kind book --id 391)
run(1 "--kind" --kind sword --id 1)
run(1 "--kind" --id 1)

if (_bad)
    message(FATAL_ERROR "WIKI FAIL")
endif()
message("WIKI OK")
