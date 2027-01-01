/// @file
/// @brief A model bent by hand in a view (castlemist/render/pose_view.h): where the dots and rings
///        are, what a drag does, and when the pose gives way to a clip.

#include "test_framework.h"

#include "pose_model_fixture.h"

#include "castlemist/extract/skeleton_nodes.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/pose_view.h"
#include "detail/pose_handles.h"

#include <windows.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

namespace r = castlemist::render;
namespace ex = castlemist::extract;

namespace {

struct Seen {
    std::shared_ptr<const ex::PoseRig> rig;
    ex::PoseEditor pose;
    r::HandleCamera camera;

    /// From the front, a bit from the side and from above when @p turned.
    explicit Seen(float turned = 0.0f)
        : rig(make()), pose(rig, ex::rest_pose(*rig)),
          camera(r::mul(r::translate({0, 0, 35}), r::mul(r::rotX(1.5707963f), r::rotY(turned))), r::lookAt({0, 0, -110}, {0, 0, 0}, {0, 1, 0}),
                 r::perspective(0.9f, 800.0f / 600.0f, 1, 500), 800, 600, 1) {}
    static std::shared_ptr<const ex::PoseRig> make() {
        const auto m = bendable_model();
        return std::make_shared<const ex::PoseRig>(ex::pose_rig(m->joints, ex::rig_node_kinds(*m)));
    }
    int joint(const char* name) const { return rig->find(name); }
    r::Vec3 place(int j) const {
        const float* p = pose.world()[static_cast<size_t>(j)].pos;
        return {p[0], p[1], p[2]};
    }
    void on_screen(int j, float& x, float& y) const { CHECK(camera.place(place(j), x, y)); }
};

constexpr r::PoseDots kBody{true, true, false, false};

struct Window {
    HWND wnd = nullptr;
    bool ok = false;
    Window() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_pose_view";
        RegisterClassW(&wc);
        wnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
        ok = r::initialize(wnd);
    }
    ~Window() {
        r::clear_model();
        r::shutdown();
        DestroyWindow(wnd);
    }
};

std::string picture() {
    const auto file = std::filesystem::temp_directory_path() / ("cm_pose_view_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    r::save_screenshot(file.string().c_str());
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), {});
    }
    std::error_code ec;
    std::filesystem::remove(file, ec);
    return bytes;
}

}  // namespace

CM_TEST(pose_view, a_dragged_hand_stays_under_the_mouse) {
    for (const float turned : {0.0f, 0.6f, -2.5f}) {
        Seen s(turned);
        const int wrist = s.joint("WristL"), hip = s.joint("HipL");
        float x, y, hx, hy;
        s.on_screen(wrist, x, y);
        s.on_screen(hip, hx, hy);
        const r::HandleHit hit = r::hit_handles(s.camera, s.pose, kBody, -1, x + 2, y - 2);
        CHECK_EQ(hit.joint, wrist);
        CHECK_EQ(hit.ring, -1);
        r::HandleDrag drag(s.camera, s.pose, hit, x, y);
        CHECK(!drag.move(s.camera, s.pose, x + 2, y));   // the hand shakes: no drag yet
        CHECK(!s.pose.can_undo());
        for (int i = 1; i <= 10; ++i) CHECK(drag.move(s.camera, s.pose, x, y - 6.0f * static_cast<float>(i)));
        float now_x, now_y;
        s.on_screen(wrist, now_x, now_y);
        CHECK_NEAR(now_x, x, 1.5f);
        CHECK_NEAR(now_y, y - 60, 1.5f);
        s.on_screen(hip, now_x, now_y);
        CHECK_NEAR(now_x, hx, 0.01f);
        CHECK_NEAR(now_y, hy, 0.01f);
        // One drag is one step.
        CHECK(s.pose.undo());
        CHECK(!s.pose.can_undo());
        s.on_screen(wrist, now_x, now_y);
        CHECK_NEAR(now_y, y, 0.01f);
    }
}

CM_TEST(pose_view, a_ring_turns_the_way_it_is_pulled) {
    int tried = 0;
    for (const float turned : {0.0f, 0.9f, 2.4f}) {
        for (int ring = 0; ring < 3; ++ring) {
            Seen s(turned);
            s.pose.set_limits(false);
            const int joint = s.joint("ShoulderR");
            float cx, cy;
            s.on_screen(joint, cx, cy);
            // Somewhere on that ring.
            std::optional<std::pair<float, float>> grab;
            for (int i = 0; i < 360 && !grab; ++i)
                for (float d = 6; d < 64 && !grab; d += 2) {
                    const float a = static_cast<float>(i) * 0.0174533f, x = cx + d * std::cos(a), y = cy + d * std::sin(a);
                    const r::HandleHit hit = r::hit_handles(s.camera, s.pose, {true, false, false, false}, joint, x, y);
                    if (hit.ring == ring) grab = {x, y};
                }
            CHECK(grab);
            if (!grab) continue;
            const ex::PoseVec a = s.pose.axis(joint, ring);
            const r::Vec3 axis = r::norm({a.x, a.y, a.z});
            const ex::PoseTurn before = s.pose.turn(joint);
            r::HandleDrag drag(s.camera, s.pose, {joint, ring}, grab->first, grab->second);
            // Around the middle by 20 degrees, or straight along the screen: whichever way it faces.
            const float gx = grab->first - cx, gy = grab->second - cy;
            for (int i = 1; i <= 20; ++i) {
                const float t = static_cast<float>(i) * 0.0174533f;
                drag.move(s.camera, s.pose, cx + gx * std::cos(t) - gy * std::sin(t), cy + gx * std::sin(t) + gy * std::cos(t));
            }
            const ex::PoseTurn after = s.pose.turn(joint);
            const float by = (ring == 0 ? after.bend - before.bend : ring == 1 ? after.side - before.side : after.turn - before.turn) * 0.0174533f;
            const float faces = r::dot(axis, s.camera.ahead);
            if (std::fabs(faces) < 0.5f) continue;   // seen from the side a circle is no way to pull it
            ++tried;
            CHECK_NEAR(std::fabs(by), 0.349f, 0.02f);
            // The arm's far end went the same way round on the screen: clockwise, y goes down.
            CHECK((by > 0) == (faces < 0));
        }
    }
    CHECK(tried >= 3);
}

CM_TEST(pose_view, only_the_dots_asked_for_can_be_hit) {
    Seen s;
    float x, y;
    const int finger = s.joint("IndexL02");
    s.on_screen(finger, x, y);
    CHECK(r::hit_handles(s.camera, s.pose, {true, false, false, false}, -1, x, y).joint < 0);
    CHECK_EQ(r::hit_handles(s.camera, s.pose, {true, false, true, false}, -1, x, y).joint, finger);
    CHECK(r::hit_handles(s.camera, s.pose, kBody, -1, 5, 5).joint < 0);
    std::vector<r::HandleVtx> none, some;
    r::draw_handles(s.camera, s.pose, {true, false, false, false}, -1, {}, none);
    CHECK(none.empty());
    r::draw_handles(s.camera, s.pose, kBody, s.joint("Head"), {}, some);
    CHECK(!some.empty() && some.size() % 3 == 0);
}

CM_TEST(pose_view, a_pose_starts_from_the_moment_and_gives_way_to_a_clip) {
    Window w;
    if (!w.ok) SKIP_NO_DEVICE("no D3D11 device");
    const auto model = bendable_model();
    r::set_model(*model);
    r::home_view(4.0f / 3.0f);
    r::set_animation(1);
    r::set_anim_time(0.5f);
    r::set_playing(true);
    CHECK(r::can_pose_by_hand());
    CHECK(!r::hand_pose());
    const std::string clip = picture();

    CHECK(r::begin_hand_pose());
    CHECK(!r::is_playing());
    CHECK(r::hand_pose() != nullptr);
    if (!r::hand_pose()) return;
    // It stands as the clip had it: the spine leans, so the head is no longer over it.
    const int head = r::hand_pose()->rig().find("Head");
    CHECK(std::fabs(r::hand_pose()->world()[static_cast<size_t>(head)].pos[1]) > 10);
    CHECK(!r::hand_pose()->changed());

    const int elbow = r::hand_pose()->rig().find("ElbowL");
    r::hand_pose()->set_turn(elbow, {80, 0, 0});
    const unsigned version = r::hand_pose_version();
    r::hand_pose_changed();
    CHECK(r::hand_pose_version() != version);
    const std::string bent = picture();
    CHECK(bent != clip);

    // The dots are on the window only when asked for.
    r::set_pose_dots({true, true, false, false});
    CHECK(picture() != bent);
    r::set_pose_dots({});
    CHECK(picture() == bent);

    // The same clip at the same moment says nothing new; another moment does.
    const float time = r::anim_time();
    r::set_anim_time(time);
    r::set_playing(false);
    CHECK(r::hand_pose() != nullptr);
    r::set_anim_time(time + 0.25f);
    CHECK(!r::hand_pose());
    CHECK(r::can_bring_back_hand_pose());
    CHECK(r::bring_back_hand_pose());
    CHECK(r::hand_pose() != nullptr);
    CHECK_NEAR(r::hand_pose()->turn(elbow).bend, 80, 0.1f);
    r::set_playing(true);
    CHECK(!r::hand_pose() && r::can_bring_back_hand_pose());
    r::set_playing(false);
    CHECK(r::bring_back_hand_pose());
    r::set_animation(-1);
    CHECK(!r::hand_pose());
    CHECK(r::bring_back_hand_pose());

    // It outlives the graphics device, and goes with the model.
    CHECK(r::recover_device(w.wnd, model.get()));
    CHECK(r::hand_pose() != nullptr);
    r::set_model(*bendable_model());
    CHECK(!r::hand_pose() && !r::can_bring_back_hand_pose());
}

CM_TEST(pose_view, each_view_has_its_own_pose) {
    Window w;
    if (!w.ok) SKIP_NO_DEVICE("no D3D11 device");
    r::set_model(*bendable_model());
    CHECK(r::begin_hand_pose());
    if (!r::hand_pose()) return;
    r::hand_pose()->set_turn(r::hand_pose()->rig().find("KneeR"), {60, 0, 0});
    const ex::PoseEditor mine = *r::hand_pose();
    r::View* other = r::create_view();
    {
        r::ViewScope scope(other);
        CHECK(!r::hand_pose());
        CHECK(!r::can_pose_by_hand());
        const HWND second = CreateWindowExW(0, L"cm_test_pose_view", L"", WS_POPUP, 0, 0, 200, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        CHECK(r::initialize(second));
        r::set_model(*bendable_model(2.0f));   // twice as big: another body
        CHECK(!r::hand_pose());
        CHECK(r::show_hand_pose(mine));
        CHECK(r::hand_pose() != nullptr);
        if (r::hand_pose()) CHECK_NEAR(r::hand_pose()->turn(r::hand_pose()->rig().find("KneeR")).bend, 60, 0.5f);
        r::clear_model();
        r::shutdown();
        DestroyWindow(second);
    }
    CHECK(r::hand_pose() != nullptr);
    r::destroy_view(other);
}
