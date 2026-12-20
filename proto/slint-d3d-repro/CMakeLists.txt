# =============================================================================
# cm_slint_d3d_repro -- the smallest window that shows whether a Slint renderer
# draws beside a native D3D11 child HWND (docs/superpowers/plans/2026-12-18-slint-shell.md,
# "Why the GPU renderer drew nothing"). Built with the browser shell; not a test.
# =============================================================================

add_executable(cm_slint_d3d_repro main.cpp)
slint_target_sources(cm_slint_d3d_repro repro.slint EDITION 1.19)
target_link_libraries(cm_slint_d3d_repro PRIVATE Slint::Slint d3d11 dxgi dwmapi gdi32 user32)
set_target_properties(cm_slint_d3d_repro PROPERTIES FOLDER "castlemist/proto")
castlemist_slint_runtime(cm_slint_d3d_repro)
castlemist_link_runtime(cm_slint_d3d_repro)
