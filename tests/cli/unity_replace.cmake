# U3: `--unity-project` reuses a folder holding Castlemist's earlier export only with --replace,
# and refuses before the archive is opened or anything is written. No Gw2.dat needed: the plan
# runs first, so the run with --replace stops later, at the missing archive.
#
#     cmake -DCLI=<gw2dat_cli> -DDIR=<scratch dir> -P unity_replace.cmake
if (NOT CLI OR NOT DIR)
    message(FATAL_ERROR "usage: cmake -DCLI=<gw2dat_cli> -DDIR=<dir> -P unity_replace.cmake")
endif()
file(REMOVE_RECURSE "${DIR}")
set(_proj "${DIR}/P")
set(_folder "${_proj}/Assets/Castlemist_Exports/Models/model_1")
file(MAKE_DIRECTORY "${_proj}/ProjectSettings" "${_folder}")
file(WRITE "${_folder}/.castlemist-export.json"
     [=[{"format":"castlemist-unity-export","version":2,"kind":"model","source":"model 1","name":"model_1","files":[{"path":"model_1.fbx","size":3,"sha1":"x"}]}]=])
file(WRITE "${_folder}/model_1.fbx" "old")
set(_failures "")

macro(run_cli)
    execute_process(COMMAND "${CLI}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
    message(STATUS "UNITY run [${ARGN}] exit ${rc}\n  out: ${out}\n  err: ${err}")
endmacro()
macro(expect what)
    if (${ARGN})
        message(STATUS "UNITY ok   ${what}")
    else()
        message(STATUS "UNITY FAIL ${what}")
        list(APPEND _failures "${what}")
    endif()
endmacro()

# 1. Without --replace: refused, naming --replace, before the archive.
run_cli(model-export --unity-project "${_proj}" --file-id 1 --dat "${DIR}/no_such.dat")
expect("refused without --replace" NOT rc EQUAL 0 AND out MATCHES "--replace")
expect("refused before the archive" NOT "${out}${err}" MATCHES "no_such.dat")
# 2. The same for npc-folder's and character-vrchat's word: --out together is refused.
run_cli(model-export --unity-project "${_proj}" --out-dir "${DIR}/o" --file-id 1 --dat "${DIR}/no_such.dat")
expect("--out-dir with --unity-project refused" NOT rc EQUAL 0 AND out MATCHES "not both")
# 3. With --replace: past the plan, stopped at the missing archive.
run_cli(model-export --unity-project "${_proj}" --file-id 1 --replace --dat "${DIR}/no_such.dat")
expect("--replace passes the plan" NOT rc EQUAL 0 AND NOT out MATCHES "--replace")
# Nothing was written or removed, and no work folder left.
file(READ "${_folder}/model_1.fbx" _fbx)
expect("the earlier export is untouched" _fbx STREQUAL "old")
file(GLOB _stages "${_proj}/Assets/Castlemist_Exports/.c*")
list(LENGTH _stages _stage_count)
expect("no work folder left" _stage_count EQUAL 0)
file(GLOB _models RELATIVE "${_proj}/Assets/Castlemist_Exports/Models" "${_proj}/Assets/Castlemist_Exports/Models/*")
expect("no other folder made" "${_models}" STREQUAL "model_1")

if (_failures)
    message(FATAL_ERROR "UNITY FAIL: ${_failures}")
endif()
message(STATUS "UNITY OK")
