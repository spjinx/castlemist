# The Unity packages as Package Manager tarballs (2026-12-19, Unity onboarding U2):
#
#   cmake --build --preset release --target unity_packages
#
# writes <build>/unity/com.castlemist.unity-<version>.tgz and com.castlemist.avatar-<version>.tgz
# (UnityPackage.cmake). The release zip carries them in tools/unity/ beside the folders, which still work when
# copied into Assets. Not part of the default build.
set(_cm_unity_out "${CMAKE_BINARY_DIR}/unity")
set(_cm_unity_cmds)
foreach (_cm_pkg Castlemist CastlemistAvatar)
    list(APPEND _cm_unity_cmds
        COMMAND "${CMAKE_COMMAND}" "-DSRC=${PROJECT_SOURCE_DIR}/tools/unity/${_cm_pkg}" "-DOUT_DIR=${_cm_unity_out}"
                "-DVERSION=${PROJECT_VERSION}" -P "${PROJECT_SOURCE_DIR}/cmake/UnityPackage.cmake")
endforeach()
add_custom_target(unity_packages
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_cm_unity_out}"
    ${_cm_unity_cmds}
    COMMENT "Unity Package Manager tarballs in ${_cm_unity_out}"
    VERBATIM)
unset(_cm_unity_cmds)
unset(_cm_unity_out)
