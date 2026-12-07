# KEY1: gw2dat_cli's protected API key store, through the CASTLEMIST_KEY_DIR seam so the real
# %APPDATA%\castlemist and any real api_keys.json are never touched. Synthetic keys only; nothing
# goes online (character --key-name with a name the store lacks fails before any request).
#
#   1. keys                      imports a plain api_keys.json (notice on stderr), keeps it
#   2. character --key-name X    reads the protected store: the error names api_keys.dpapi
#   3. keys --delete-plain       deletes the plain file only on that flag; no .bak, keys kept
#   4. keys --plain-keys         opt-in plain mode: no protected store is created
#   5. CASTLEMIST_PLAIN_KEYS=1   the same opt-in from the environment
#   6. a damaged store           a clear error, the store and the plain file left as they are
#   R12. a value or a repeat after --delete-plain / --plain-keys, or a word after --key-stdin,
#        is an error before anything is imported or deleted
#
#     cmake -DCLI=<gw2dat_cli> -DDIR=<scratch dir> -P keys_store.cmake
if (NOT CLI OR NOT DIR)
    message(FATAL_ERROR "usage: cmake -DCLI=<gw2dat_cli> -DDIR=<dir> -P keys_store.cmake")
endif()
file(REMOVE_RECURSE "${DIR}")
file(MAKE_DIRECTORY "${DIR}/protected" "${DIR}/plain" "${DIR}/plain_env" "${DIR}/damaged")
set(_plain [=[{"keys": [{"name": "Main", "key": "SYNTHETIC-CLI-KEY-0000"}, {"name": "Alt", "key": "SYNTHETIC-CLI-KEY-1111"}]}
]=])
foreach(d protected plain plain_env damaged)
    file(WRITE "${DIR}/${d}/api_keys.json" "${_plain}")
endforeach()
file(SHA256 "${DIR}/protected/api_keys.json" _plain_hash)
unset(ENV{CASTLEMIST_PLAIN_KEYS})
unset(ENV{GW2_API_KEY})
set(_failures "")

macro(run_cli dir)
    set(ENV{CASTLEMIST_KEY_DIR} "${dir}")
    execute_process(COMMAND "${CLI}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
    string(STRIP "${out}" out)
    string(STRIP "${err}" err)
    message(STATUS "KEYS run [${ARGN}] exit ${rc}\n  out: ${out}\n  err: ${err}")
    if ("${out}${err}" MATCHES "SYNTHETIC-CLI-KEY")
        list(APPEND _failures "a key value was printed by [${ARGN}]")
    endif()
endmacro()

# expect(<what> <if() condition...>)
macro(expect what)
    if (${ARGN})
        message(STATUS "KEYS ok   ${what}")
    else()
        message(STATUS "KEYS FAIL ${what}")
        list(APPEND _failures "${what}")
    endif()
endmacro()

function(listing dir outvar)
    file(GLOB names RELATIVE "${dir}" "${dir}/*")
    list(SORT names)
    string(REPLACE ";" "," names "${names}")
    set(${outvar} "${names}" PARENT_SCOPE)
endfunction()

# 1. migration
set(P "${DIR}/protected")
run_cli("${P}" keys)
expect("keys exits 0" rc EQUAL 0)
string(FIND "${out}" "\"imported\":2" at)
expect("keys reports 2 imported" NOT at EQUAL -1)
string(FIND "${out}" "\"mode\":\"protected\"" at)
expect("keys is in protected mode" NOT at EQUAL -1)
string(FIND "${out}" "\"names\":[\"Main\",\"Alt\"]" at)
expect("keys lists the names" NOT at EQUAL -1)
string(FIND "${err}" "notice: imported 2 API keys" at)
expect("keys prints the import notice" NOT at EQUAL -1)
string(FIND "${err}" "keys --delete-plain" at)
expect("the notice names the delete flag" NOT at EQUAL -1)
file(SHA256 "${P}/api_keys.json" h)
expect("the plain file is unchanged after the import" h STREQUAL _plain_hash)
listing("${P}" l)
expect("only the store was added (got ${l})" l STREQUAL "api_keys.dpapi,api_keys.json")
file(READ "${P}/api_keys.dpapi" raw HEX LIMIT 8)
expect("the store starts with CMKEYS1" raw STREQUAL "434d4b455953310a")

# 2. --key-name reads the protected store
run_cli("${P}" character --key-name Nobody)
expect("character --key-name with an unknown name exits 1" rc EQUAL 1)
string(FIND "${out}" "no saved key named 'Nobody' in" at)
expect("the error says the name is not saved" NOT at EQUAL -1)
string(FIND "${out}" "api_keys.dpapi" at)
expect("the error names the protected store" NOT at EQUAL -1)
string(FIND "${err}" "still there" at)
expect("the left-over plain file is noted" NOT at EQUAL -1)
file(SHA256 "${P}/api_keys.json" h)
expect("the plain file is unchanged by --key-name" h STREQUAL _plain_hash)

# R12: the switches take no value and come once; nothing is deleted or switched otherwise
foreach(bad "keys;--delete-plain;false" "keys;--delete-plain;--delete-plain" "keys;--plain-keys;false"
            "keys;--plain-keys;--plain-keys" "character;--key-stdin;stray")
    run_cli("${P}" ${bad})
    expect("[${bad}] exits 1" rc EQUAL 1)
    set(said 0)
    if ("${out}" MATCHES "takes no value|more than once")
        set(said 1)
    endif()
    expect("[${bad}] says why" said EQUAL 1)
    file(SHA256 "${P}/api_keys.json" h)
    expect("[${bad}] leaves the plain file" h STREQUAL _plain_hash)
endforeach()

# 3. delete only on the flag
run_cli("${P}" keys --delete-plain)
expect("keys --delete-plain exits 0" rc EQUAL 0)
string(FIND "${out}" "\"deleted_plain\":true" at)
expect("keys --delete-plain reports the deletion" NOT at EQUAL -1)
string(FIND "${out}" "\"names\":[\"Main\",\"Alt\"]" at)
expect("the keys are still there after the deletion" NOT at EQUAL -1)
listing("${P}" l)
expect("only the store is left, no .bak (got ${l})" l STREQUAL "api_keys.dpapi")

# 4. opt-in plain mode by flag
set(Q "${DIR}/plain")
run_cli("${Q}" keys --plain-keys)
expect("keys --plain-keys exits 0" rc EQUAL 0)
string(FIND "${out}" "\"mode\":\"plain\"" at)
expect("--plain-keys is plain mode" NOT at EQUAL -1)
string(FIND "${out}" "\"names\":[\"Main\",\"Alt\"]" at)
expect("plain mode reads the plain file" NOT at EQUAL -1)
run_cli("${Q}" character --plain-keys --key-name Nobody)
string(FIND "${out}" "api_keys.json" at)
expect("--key-name in plain mode names api_keys.json" NOT at EQUAL -1)
listing("${Q}" l)
expect("plain mode creates no store (got ${l})" l STREQUAL "api_keys.json")

# 5. opt-in plain mode by environment
set(ENV{CASTLEMIST_PLAIN_KEYS} "1")
run_cli("${DIR}/plain_env" keys)
unset(ENV{CASTLEMIST_PLAIN_KEYS})
string(FIND "${out}" "\"mode\":\"plain\"" at)
expect("CASTLEMIST_PLAIN_KEYS=1 is plain mode" NOT at EQUAL -1)
listing("${DIR}/plain_env" l)
expect("CASTLEMIST_PLAIN_KEYS=1 creates no store (got ${l})" l STREQUAL "api_keys.json")

# 6. a damaged store is reported and kept; the plain file is not imported over it
set(D "${DIR}/damaged")
# (CMake writes text with CRLF on Windows, so this is "not a store"; the unit test
# key_vault.damaged_store_fails_clearly_and_is_kept covers a store that does not decrypt.)
file(WRITE "${D}/api_keys.dpapi" "not a dpapi blob")
file(SHA256 "${D}/api_keys.dpapi" dh)
run_cli("${D}" keys --delete-plain)
expect("a damaged store fails" rc EQUAL 1)
string(FIND "${out}" "is not a castlemist protected key store" at)
expect("the error says the store is not readable" NOT at EQUAL -1)
string(FIND "${out}" "left as it is" at)
expect("the error says the store was left as it is" NOT at EQUAL -1)
run_cli("${D}" character --key-name Main)
expect("--key-name on a damaged store fails" rc EQUAL 1)
string(FIND "${out}" "api_keys.dpapi" at)
expect("--key-name names the damaged store" NOT at EQUAL -1)
file(SHA256 "${D}/api_keys.dpapi" h)
expect("the damaged store is not overwritten" h STREQUAL dh)
file(SHA256 "${D}/api_keys.json" h)
expect("the plain file beside a damaged store is kept" h STREQUAL _plain_hash)

unset(ENV{CASTLEMIST_KEY_DIR})
if (_failures)
    message(STATUS "KEYS FAIL: ${_failures}")
else()
    message(STATUS "KEYS OK")
endif()
