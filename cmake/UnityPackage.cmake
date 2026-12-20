# Script mode: one Unity package folder (tools/unity/Castlemist or CastlemistAvatar) as a Unity Package Manager
# tarball, for "Add package from tarball...". Run by the unity_packages target (UnityPackages.cmake):
#
#   cmake -DSRC=<package folder with package.json> -DOUT_DIR=<dir> -DVERSION=<x.y.z> -P UnityPackage.cmake
#
# Writes <OUT_DIR>/<name>-<VERSION>.tgz with every file under package/ (npm's layout, which Unity expects).
# The repository keeps no .meta files, and Unity ignores any asset without one in a read-only package, so each
# file and folder gets a .meta with a fixed GUID: the MD5 of "<name>/<relative path>". The same release always
# gives the same GUIDs. Folders ending in "~" are left out, as Unity skips them.
cmake_minimum_required(VERSION 3.21)
foreach (v SRC OUT_DIR VERSION)
    if (NOT DEFINED ${v})
        message(FATAL_ERROR "UnityPackage.cmake: pass -D${v}=...")
    endif()
endforeach()

file(READ "${SRC}/package.json" pkg)
string(JSON name GET "${pkg}" name)
string(JSON pkg SET "${pkg}" version "\"${VERSION}\"")
# The avatar package needs the core one (its code uses Castlemist.Editor): pin that dependency to the same release.
string(JSON core_dep ERROR_VARIABLE no_core_dep GET "${pkg}" dependencies com.castlemist.unity)
if (NOT no_core_dep)
    string(JSON pkg SET "${pkg}" dependencies com.castlemist.unity "\"${VERSION}\"")
endif()

set(stage "${OUT_DIR}/stage-${name}")
file(REMOVE_RECURSE "${stage}")
file(MAKE_DIRECTORY "${stage}/package")

file(GLOB_RECURSE entries LIST_DIRECTORIES true RELATIVE "${SRC}" "${SRC}/*")
list(SORT entries)
set(count 0)
foreach (rel IN LISTS entries)
    if (rel MATCHES "(^|/)[^/]*~(/|$)" OR rel MATCHES "\\.meta$" OR rel STREQUAL "package.json")
        continue()
    endif()
    string(MD5 guid "${name}/${rel}")
    set(dst "${stage}/package/${rel}")
    if (IS_DIRECTORY "${SRC}/${rel}")
        file(MAKE_DIRECTORY "${dst}")
        file(WRITE "${dst}.meta" "fileFormatVersion: 2\nguid: ${guid}\nfolderAsset: yes\nDefaultImporter:\n  externalObjects: {}\n  userData: \n  assetBundleName: \n  assetBundleVariant: \n")
    else()
        get_filename_component(dir "${dst}" DIRECTORY)
        file(MAKE_DIRECTORY "${dir}")
        file(COPY_FILE "${SRC}/${rel}" "${dst}")
        file(WRITE "${dst}.meta" "fileFormatVersion: 2\nguid: ${guid}\n")
        math(EXPR count "${count} + 1")
    endif()
endforeach()
file(WRITE "${stage}/package/package.json" "${pkg}\n")
string(MD5 guid "${name}/package.json")
file(WRITE "${stage}/package/package.json.meta" "fileFormatVersion: 2\nguid: ${guid}\n")

set(tgz "${OUT_DIR}/${name}-${VERSION}.tgz")
file(REMOVE "${tgz}")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar czf "${tgz}" package
                WORKING_DIRECTORY "${stage}" RESULT_VARIABLE rc)
if (NOT rc EQUAL 0)
    message(FATAL_ERROR "UnityPackage.cmake: tar failed (${rc})")
endif()
file(REMOVE_RECURSE "${stage}")
message(STATUS "Unity package: ${tgz} (${count} files)")
