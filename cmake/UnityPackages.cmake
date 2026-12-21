# The Unity packages as Package Manager tarballs and VPM (VCC / ALCOM) zips (2026-12-19, Unity onboarding U2;
# v0.6.1: VPM zips, one script for both):
#
#   cmake --build --preset release --target unity_packages
#
# writes <build>/unity/com.castlemist.unity-<version>.tgz and .zip, and the same for com.castlemist.avatar
# (tools/unity/make_vpm.py --no-listing). The release zip carries the tarballs in tools/unity/ beside the folders,
# which still work when copied into Assets; the VPM zips are uploaded to the GitHub release by hand. The VPM listing
# (docs/vpm.json) is updated by running make_vpm.py without --no-listing at release time. Not part of the default
# build; skipped without a Python 3 interpreter.
find_package(Python3 COMPONENTS Interpreter QUIET)
if (Python3_Interpreter_FOUND)
    add_custom_target(unity_packages
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/unity/make_vpm.py"
                --out "${CMAKE_BINARY_DIR}/unity" --version "${PROJECT_VERSION}" --no-listing
        COMMENT "Unity Package Manager tarballs and VPM zips in ${CMAKE_BINARY_DIR}/unity"
        VERBATIM)
else()
    message(STATUS "unity_packages: no Python 3 interpreter, target not added")
endif()
