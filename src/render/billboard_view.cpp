/// @file
/// @brief The model view's bones that turn to the camera (castlemist/extract/billboard_pose.h).

#include "castlemist/extract/billboard_pose.h"
#include "detail/state.h"

namespace castlemist::render {

void turn_billboards(std::vector<castlemist::granny::PoseXform>& pose) {
    if (!g_billboards.any()) return;
    Vec3 eye;
    Mat4 view, proj;
    main_camera(eye, view, proj);
    // The orbit turns the model, not the camera: seen from the model's side it is the camera that goes round it.
    const Mat4 orbit = giz_view_transform();
    const auto from_view = [&](int axis, float out[3]) {   // a column of a row-vector view matrix is a camera axis
        for (int i = 0; i < 3; ++i) {
            out[i] = 0;
            for (int k = 0; k < 3; ++k) out[i] += orbit.m[i * 4 + k] * view.m[k * 4 + axis];
        }
    };
    float up[3], look[3];
    from_view(1, up);
    from_view(2, look);
    castlemist::extract::BillboardView turns = castlemist::extract::billboard_view(look, up);
    if (!gizmo_identity()) turns = castlemist::extract::billboard_in(turns, object_matrix().m);
    if (g_guest_place) turns = castlemist::extract::billboard_in(turns, g_guest_place->m);
    g_billboards.turn(pose, turns);
}

} // namespace castlemist::render
