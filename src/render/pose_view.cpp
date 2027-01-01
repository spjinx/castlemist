/// @file
/// @brief castlemist/render/pose_view.h: the current view's hand pose, and its dots on the screen.

#include "castlemist/render/pose_view.h"

#include <cstring>
#include <utility>

#include "castlemist/extract/pose_file.h"
#include "detail/state.h"

namespace castlemist::render {
namespace {

namespace ex = castlemist::extract;

const std::shared_ptr<const ex::PoseRig>& rig() {
    if (!g_by_hand.rig) g_by_hand.rig = std::make_shared<const ex::PoseRig>(ex::pose_rig(g_joints, g_joint_kinds));
    return g_by_hand.rig;
}

bool on() { return g_by_hand.now.on() && g_by_hand.now.world().size() == g_joints.size(); }

HandleCamera handle_camera() {
    Vec3 eye;
    Mat4 view, proj;
    main_camera(eye, view, proj);
    const UINT dpi = g_hwnd ? GetDpiForWindow(g_hwnd) : 96;
    return {model_matrix(), view, proj, static_cast<float>(g_w), static_cast<float>(g_h), static_cast<float>(dpi ? dpi : 96) / 96.0f};
}

/// Another pose (or none) is on show from now on.
void show(ex::PoseEditor pose) {
    g_by_hand.now = std::move(pose);
    g_by_hand.drag = {};
    g_by_hand.under = {};
    hand_pose_changed();
}

} // namespace

bool can_pose_by_hand() { return g_has_model && !g_scene_mode && !g_joints.empty() && rig()->usable(); }

bool begin_hand_pose() {
    if (on()) return true;
    if (!can_pose_by_hand()) return false;
    ex::RigPose start;
    if (rig_posed()) {   // without the bones that face the camera: they are turned anew in every frame
        compute_clip_world(start);
        g_aim.apply(start);
    } else start = ex::rest_pose(*rig());   // the rest pose as drawn has no turns of its own
    if (start.size() != g_joints.size()) return false;
    g_anim_playing = false;
    show(ex::PoseEditor(rig(), start));
    return true;
}

void end_hand_pose() {
    if (!g_by_hand.now.on()) return;
    g_by_hand.kept = std::move(g_by_hand.now);
    show({});
}

bool can_bring_back_hand_pose() { return !on() && g_by_hand.kept.on() && g_by_hand.kept.world().size() == g_joints.size(); }

bool bring_back_hand_pose() {
    if (!can_bring_back_hand_pose()) return false;
    g_anim_playing = false;
    show(std::move(g_by_hand.kept));
    g_by_hand.kept = {};
    return true;
}

bool show_hand_pose(const ex::PoseEditor& other) {
    if (!other.on() || !can_pose_by_hand()) return false;
    if (other.world().size() == g_joints.size() && ex::pose_body(other.rig()) == ex::pose_body(*rig())) {
        g_anim_playing = false;
        show(other);
        return true;
    }
    ex::PoseEditor here(rig(), ex::rest_pose(*rig()));
    here.set_limits(other.limits());
    here.set_feet_stay(other.feet_stay());
    if (!ex::apply_pose(here, ex::keep_pose(other, "", ""))) return false;
    g_anim_playing = false;
    show(std::move(here));
    return true;
}

ex::PoseEditor* hand_pose() { return on() ? &g_by_hand.now : nullptr; }

void hand_pose_changed() {
    ++g_by_hand.version;
    rebuild_skel_lines();
}

unsigned hand_pose_version() { return g_by_hand.version; }

bool set_hand_shape(ex::PoseSide side, ex::HandShape shape) {
    if (!on()) return false;
    ex::HandTurns turns;
    if (!ex::hand_from_clips(*rig(), g_joints, g_clips, shape, turns)) turns = ex::usual_hand(shape);
    if (!g_by_hand.now.set_hand(side, turns)) return false;
    hand_pose_changed();
    return true;
}

void set_pose_dots(PoseDots dots) {
    if (dots == g_by_hand.dots) return;
    g_by_hand.dots = dots;
    if (!dots.on) g_by_hand.drag = {}, g_by_hand.under = {};
    ++g_by_hand.version;
}
PoseDots pose_dots() { return g_by_hand.dots; }

int picked_joint() { return on() ? g_by_hand.picked : -1; }
void pick_joint(int joint) {
    if (joint < -1 || joint >= static_cast<int>(g_joints.size()) || joint == g_by_hand.picked) return;
    g_by_hand.picked = joint;
    ++g_by_hand.version;
}

bool pose_press(int x, int y) {
    if (!on() || !g_by_hand.dots.on) return false;
    const HandleCamera camera = handle_camera();
    const float px = static_cast<float>(x), py = static_cast<float>(y);
    const HandleHit hit = hit_handles(camera, g_by_hand.now, g_by_hand.dots, g_by_hand.picked, px, py);
    if (hit.joint < 0) return false;
    pick_joint(hit.joint);
    g_by_hand.under = hit;
    g_by_hand.drag = HandleDrag(camera, g_by_hand.now, hit, px, py);
    return true;
}

bool pose_move(int x, int y) {
    if (!on() || !g_by_hand.dots.on) return false;
    const HandleCamera camera = handle_camera();
    const float px = static_cast<float>(x), py = static_cast<float>(y);
    if (g_by_hand.drag.held()) {
        if (!g_by_hand.drag.move(camera, g_by_hand.now, px, py)) return false;
        hand_pose_changed();
        return true;
    }
    const HandleHit hit = hit_handles(camera, g_by_hand.now, g_by_hand.dots, g_by_hand.picked, px, py);
    return std::exchange(g_by_hand.under, hit) != hit;
}

void pose_release() {
    g_by_hand.drag = {};
    ++g_by_hand.version;
}
bool pose_held() { return g_by_hand.drag.held(); }

// ---- for the rest of the renderer (detail/state.h) --------------------------------------

bool by_hand(std::vector<castlemist::granny::PoseXform>& out) {
    if (!on()) return false;
    out = g_by_hand.now.world();
    return true;
}

void forget_hand_pose() {
    const PoseDots dots = g_by_hand.dots;
    const unsigned version = g_by_hand.version + 1;
    g_by_hand = {};
    g_by_hand.dots = dots;
    g_by_hand.version = version;
}

void draw_pose_handles() {
    if (!on() || !g_by_hand.dots.on || !g_gizVs || !g_gizPs || !g_gizIl || !g_rtv) return;
    std::vector<HandleVtx> flat;
    draw_handles(handle_camera(), g_by_hand.now, g_by_hand.dots, g_by_hand.picked, g_by_hand.under, flat);
    if (flat.empty()) return;
    std::vector<ColVtx> verts;
    verts.reserve(flat.size());
    for (const HandleVtx& v : flat)
        verts.push_back({v.x / static_cast<float>(g_w) * 2 - 1, 1 - v.y / static_cast<float>(g_h) * 2, 0.5f, v.r, v.g, v.b, v.a});
    if (verts.size() > g_giz_vert_cap || !g_gizVb) {
        g_giz_vert_cap = static_cast<UINT>(verts.size() + 4096);
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = g_giz_vert_cap * sizeof(ColVtx);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        g_gizVb.Reset();
        if (FAILED(g_dev->CreateBuffer(&bd, nullptr, &g_gizVb))) return;
    }
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(g_ctx->Map(g_gizVb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, verts.data(), verts.size() * sizeof(ColVtx));
    g_ctx->Unmap(g_gizVb.Get(), 0);
    if (FAILED(g_ctx->Map(g_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    CB cb{};
    cb.mvp = identity();
    cb.exposure = g_light_intensity;
    std::memcpy(ms.pData, &cb, sizeof cb);
    g_ctx->Unmap(g_cb.Get(), 0);

    ID3D11RenderTargetView* target[] = {g_rtv.Get()};
    g_ctx->OMSetRenderTargets(1, target, nullptr);
    const D3D11_VIEWPORT vp{0, 0, static_cast<float>(g_w), static_cast<float>(g_h), 0, 1};
    g_ctx->RSSetViewports(1, &vp);
    const float factor[4] = {0, 0, 0, 0};
    g_ctx->OMSetBlendState(g_blendAlpha.Get(), factor, 0xffffffff);
    g_ctx->OMSetDepthStencilState(g_dssNoDepth.Get(), 0);
    g_ctx->RSSetState(g_rsSolid.Get());
    const UINT stride = sizeof(ColVtx), offset = 0;
    ID3D11Buffer* vbs[] = {g_gizVb.Get()};
    g_ctx->IASetInputLayout(g_gizIl.Get());
    g_ctx->IASetVertexBuffers(0, 1, vbs, &stride, &offset);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_gizVs.Get(), nullptr, 0);
    g_ctx->PSSetShader(g_gizPs.Get(), nullptr, 0);
    ID3D11Buffer* cbs[] = {g_cb.Get()};
    g_ctx->VSSetConstantBuffers(0, 1, cbs);
    g_ctx->Draw(static_cast<UINT>(verts.size()), 0);
}

} // namespace castlemist::render
