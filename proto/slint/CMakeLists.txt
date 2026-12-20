# =============================================================================
# cm_proto_slint -- the Slint prototype of the new browser shell.
#
# Only added when CASTLEMIST_PROTO_SLINT is ON (default OFF; see the root
# CMakeLists.txt). With the option off this directory is never read, so the
# normal build and the gates are unchanged.
#
# Slint itself is fetched by cmake/Slint.cmake (the same pinned release the real
# shell, src/shell/, is built with); see there for what configuring needs.
#
# Licence: Slint is GPL-3.0-only OR the Slint Royalty-free Desktop, Mobile and
# Web Applications License 2.0 OR a commercial licence. This prototype is a
# desktop application and uses the royalty-free licence; its attribution
# requirement is met by the "About" panel, which shows Slint's AboutSlint
# element.
# =============================================================================

# Slint itself: the pinned release the shell uses (cmake/Slint.cmake).
include(Slint)

file(GLOB _cm_proto_slint_srcs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
add_executable(cm_proto_slint WIN32 ${_cm_proto_slint_srcs})
slint_target_sources(cm_proto_slint ui/browser.slint EDITION 1.19)
# Castlemist's own layers: the index (db), the format dispatcher (extract), the
# D3D11 model viewer (render), and from ui only the info panel text and the
# Texture Gallery's DDS decoder (the latter through its internal header).
target_link_libraries(cm_proto_slint PRIVATE Slint::Slint castlemist::ui castlemist::render castlemist::extract
                                             castlemist::db ext::stb psapi)
target_include_directories(cm_proto_slint PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src/ui")
set_target_properties(cm_proto_slint PROPERTIES FOLDER "castlemist/proto")

castlemist_slint_runtime(cm_proto_slint)
castlemist_link_runtime(cm_proto_slint)
