/// @file
/// @brief The pose maker's controller (castlemist/ui/shell_pose.h) on a made-up body: the panel's
///        numbers, the mouse on the dots, the files, photo mode and the 3D print with a pose.

#include "test_framework.h"

#include "pose_model_fixture.h"

#include "castlemist/extract/pose_file.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_photo.h"
#include "castlemist/ui/shell_pose.h"
#include "castlemist/ui/shell_print.h"

#include <windows.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace shell = castlemist::ui::shell;
namespace fs = std::filesystem;
namespace r = castlemist::render;
namespace ex = castlemist::extract;
using castlemist::ui::ModelSurface;
using Tool = shell::PoseTool;

namespace {

struct Panel {
    HWND top = nullptr;
    std::unique_ptr<ModelSurface> view;
    std::unique_ptr<Tool> tool;
    fs::path folder = fs::temp_directory_path() / ("cm_test_pose_" + std::to_string(GetCurrentProcessId()));

    Panel() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"cm_test_pose_tool";
        RegisterClassW(&wc);
        top = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 480, 360, nullptr, nullptr, wc.hInstance, nullptr);
        view = ModelSurface::create(top);
        if (!view) return;
        view->place({0, 0, 480, 360});
        view->set_model(bendable_model());
    }
    ~Panel() {
        tool.reset();
        view.reset();
        DestroyWindow(top);
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    shell::PoseView pose_view() {
        shell::PoseView v;
        v.run = [this](const std::function<void()>& what, bool edits) { return view->in_view(what, edits); };
        v.name = [] { return std::string("Test body"); };
        return v;
    }
    Tool& open() {
        tool = std::make_unique<Tool>(pose_view(), folder);
        tool->start();
        return *tool;
    }
    ex::PoseTurn turn(const char* joint) {
        ex::PoseTurn t{-999, -999, -999};
        view->in_view([&] {
            if (const auto* p = r::hand_pose()) t = p->turn(p->rig().find(joint));
        }, false);
        return t;
    }
    void pick(const char* joint) {
        view->in_view([&] {
            if (const auto* p = r::hand_pose()) r::pick_joint(p->rig().find(joint));
        }, true);
        tool->poll();
    }
    size_t files() const {
        std::error_code ec;
        size_t n = 0;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) ++n;
        return n;
    }
};

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

}  // namespace

CM_TEST(shell_pose, sliders_undo_mirror_and_limits) {
    Panel p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    p.view->play_clip(1);
    Tool& t = p.open();
    CHECK(t.state().ok && t.state().posing);
    CHECK(!p.view->playing());
    CHECK(t.state().sides && t.state().fingers && t.state().feet);
    CHECK(t.state().joint.empty());
    CHECK(!t.state().can_undo && !t.state().changed);

    p.pick("ElbowL");
    CHECK_EQ(t.state().joint, std::string("Left elbow"));
    CHECK(t.state().sliders[0].on);
    CHECK(t.state().sliders[0].high < 180);
    for (int v = 10; v <= 90; v += 10) t.set_slider(0, v);
    CHECK_EQ(t.state().sliders[0].value, 90);
    CHECK(t.state().changed && t.state().can_undo);
    t.undo();   // one pull of the slider is one step
    CHECK_EQ(t.state().sliders[0].value, 0);
    CHECK(!t.state().can_undo && t.state().can_redo);
    t.redo();
    CHECK_EQ(t.state().sliders[0].value, 90);
    t.set_slider(0, 500);   // no elbow goes that far
    CHECK_EQ(t.state().sliders[0].value, t.state().sliders[0].high);
    t.set_slider(0, 90);

    CHECK_NEAR(p.turn("ElbowR").bend, 0, 1.0f);
    t.mirror(Tool::Mirror::LeftToRight);
    CHECK_NEAR(p.turn("ElbowR").bend, 90, 0.5f);
    t.reset_joint();
    CHECK_NEAR(p.turn("ElbowL").bend, 0, 1.0f);
    CHECK_NEAR(p.turn("ElbowR").bend, 90, 0.5f);
    t.reset_all();
    CHECK(!t.state().changed);

    t.set_limits(false);
    CHECK(!t.state().limits);
    t.set_slider(0, -100);
    CHECK_EQ(t.state().sliders[0].value, -100);

    t.set_hand(Tool::Hands::Left, ex::HandShape::Fist);
    CHECK(p.turn("IndexL01").bend > 30);
    CHECK_NEAR(p.turn("IndexR01").bend, 0, 1.0f);

    r::PoseDots dots;
    dots.body = false;
    dots.fingers = true;
    t.set_dots(dots);
    CHECK(t.state().dots.on && t.state().dots.fingers && !t.state().dots.body);
}

CM_TEST(shell_pose, a_clip_takes_its_place_and_it_comes_back) {
    Panel p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    Tool& t = p.open();
    p.pick("KneeL");
    t.set_slider(0, 70);
    p.view->play_clip(1);
    t.poll();
    CHECK(!t.state().posing && t.state().can_bring_back);
    t.bring_back();
    CHECK(t.state().posing && !p.view->playing());
    CHECK_NEAR(p.turn("KneeL").bend, 70, 0.6f);
    // Closed: the dots go and the pose stays.
    p.tool.reset();
    CHECK_NEAR(p.turn("KneeL").bend, 70, 0.6f);
    p.view->in_view([] { CHECK(!r::pose_dots().on); }, false);
    // Another model: a new start.
    Tool& again = p.open();
    p.view->set_model(bendable_model(2));
    again.poll();
    CHECK(again.state().ok && !again.state().posing && !again.state().can_bring_back);
    // One without bones.
    auto bare = std::make_shared<ModelPreview>(*bendable_model());
    bare->joints.clear();
    p.view->set_model(bare);
    again.poll();
    CHECK(!again.state().ok);
    again.start();
    CHECK(!again.state().posing);
    p.view->set_model(nullptr);
    again.poll();
    again.undo();
    again.set_slider(0, 10);
    CHECK(!again.state().ok);
}

CM_TEST(shell_pose, the_mouse_bends_on_a_dot_and_turns_the_view_beside_it) {
    Panel p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    Tool& t = p.open();
    const HWND h = p.view->window();
    const auto send = [h](UINT msg, WPARAM keys, int x, int y) { SendMessageW(h, msg, keys, MAKELPARAM(x, y)); };
    // Where a dot is: the place where pressing picks it.
    int at_x = -1, at_y = -1, wrist = -1;
    p.view->in_view([&] {
        wrist = r::hand_pose()->rig().find("WristL");
        for (int y = 2; y < 360 && at_x < 0; y += 4)
            for (int x = 2; x < 480 && at_x < 0; x += 4) {
                if (r::pose_press(x, y) && r::picked_joint() == wrist) at_x = x, at_y = y;
                r::pose_release();
            }
        r::pick_joint(-1);
    }, true);
    CHECK(at_x > 0);
    const r::Camera before = p.view->snapshot().camera;

    send(WM_MOUSEMOVE, 0, at_x, at_y);
    send(WM_LBUTTONDOWN, MK_LBUTTON, at_x, at_y);
    for (int i = 1; i <= 8; ++i) send(WM_MOUSEMOVE, MK_LBUTTON, at_x, at_y - 5 * i);
    send(WM_LBUTTONUP, 0, at_x, at_y - 40);
    t.poll();
    CHECK_EQ(t.state().joint, std::string("Left hand"));
    CHECK(t.state().changed && t.state().can_undo);
    CHECK(std::fabs(p.turn("ElbowL").bend) > 5 || std::fabs(p.turn("ShoulderL").bend) > 5 || std::fabs(p.turn("ShoulderL").side) > 5);
    const r::Camera after = p.view->snapshot().camera;
    CHECK(std::memcmp(&before, &after, sizeof before) == 0);
    t.undo();
    CHECK(!t.state().changed);

    // Beside the model the view turns as ever.
    send(WM_LBUTTONDOWN, MK_LBUTTON, 4, 4);
    send(WM_MOUSEMOVE, MK_LBUTTON, 44, 24);
    send(WM_LBUTTONUP, 0, 44, 24);
    const r::Camera turned = p.view->snapshot().camera;
    CHECK(std::memcmp(&before, &turned, sizeof before) != 0);
    t.poll();
    CHECK(!t.state().changed);
}

// A pose's name is never a way out of its folder, nor one of Windows' own device names.
CM_TEST(shell_pose, an_odd_name_stays_in_the_folder) {
    Panel p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    Tool& t = p.open();
    p.pick("ElbowL");
    t.set_slider(0, 80);
    for (const char* name : {"NUL", "..\\..\\out", "C:/out"}) CHECK(t.save(name) == Tool::Kept::Yes);
    CHECK_EQ(p.files(), size_t(3));
    CHECK(fs::exists(p.folder / "NUL_.txt"));
    for (const auto& s : t.saved()) CHECK(s.file.parent_path() == p.folder);
}

CM_TEST(shell_pose, poses_are_kept_and_asked_about) {
    Panel p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    Tool& t = p.open();
    CHECK(t.saved().empty());
    CHECK(!fs::exists(p.folder));   // looking makes no folder
    p.pick("ElbowL");
    t.set_slider(0, 80);
    CHECK(t.save("   ") == Tool::Kept::No);
    CHECK(t.save(" My wave: 1/2 ") == Tool::Kept::Yes);
    CHECK_EQ(p.files(), size_t(1));
    CHECK_EQ(t.saved().size(), size_t(1));
    if (t.saved().empty()) return;
    CHECK_EQ(t.saved()[0].name, std::string("My wave: 1/2"));
    CHECK_EQ(t.saved()[0].model, std::string("Test body"));
    const std::string first = read(t.saved()[0].file);

    t.set_slider(0, 20);
    CHECK(t.save("My wave: 1/2") == Tool::Kept::Ask);
    CHECK(read(t.saved()[0].file) == first);
    CHECK(t.save("My wave: 1/2", true) == Tool::Kept::Yes);
    CHECK(read(t.saved()[0].file) != first);
    CHECK_EQ(p.files(), size_t(1));

    // Files of others in the folder do no harm, and a pose put there by hand shows up.
    std::ofstream(p.folder / "notes.txt") << "Buy milk";
    std::ofstream(p.folder / "Other.txt", std::ios::binary) << first;
    for (int i = 0; i < 12; ++i) t.poll();
    CHECK_EQ(t.saved().size(), size_t(2));

    // On another body, from the rest pose.
    const auto longer = bendable_model(2);   // twice as big alone is the same body
    for (ModelJoint& j : longer->joints)
        if (j.name == "AnkleR") j.pos[2] += 4, j.localPos[2] += 4, j.invWorld[14] -= 4;
    p.view->set_model(longer);
    t.poll();
    int row = -1;
    for (size_t i = 0; i < t.saved().size(); ++i)
        if (t.saved()[i].file.filename() == "Other.txt") row = static_cast<int>(i);
    t.load(row);
    CHECK(t.state().posing);
    CHECK_NEAR(p.turn("ElbowL").bend, 80, 0.5f);
    CHECK(has(t.status(), "another body"));
    t.undo();
    CHECK_NEAR(p.turn("ElbowL").bend, 0, 0.5f);

    fs::remove(p.folder / "Other.txt");
    t.load(row);
    CHECK(has(t.status(), "not there"));
    CHECK_EQ(t.saved().size(), size_t(1));
    t.load(99);
}

CM_TEST(shell_pose, photo_mode_and_the_print_take_it) {
    Panel p;
    if (!p.view) SKIP_NO_DEVICE("no D3D11 device");
    p.view->pose_clip(1, 0.5f);
    Tool& t = p.open();
    p.pick("ShoulderL");
    t.set_slider(1, 60);
    const float side = p.turn("ShoulderL").side;
    CHECK(side > 30);

    const auto source = shell::print_source_of(p.view.get(), "Print");
    CHECK(source && source->pose.by_hand.size() == p.view->model()->joints.size());

    shell::PhotoSource from;
    from.name = "Test";
    from.follow([&] { return p.view.get(); });
    shell::PhotoTool photo(p.top, std::move(from));
    photo.start();
    CHECK(photo.by_hand() && photo.pose_ok());
    CHECK_EQ(photo.pose_name(), std::string("Your own pose"));
    CHECK_EQ(photo.pose_row(), -1);

    // Bent further in photo mode: the view it came from keeps its own.
    {
        Tool there(photo.pose_view(), p.folder);
        CHECK(there.state().posing);
        photo.surface()->in_view([] { r::pick_joint(r::hand_pose()->rig().find("KneeL")); }, true);
        there.poll();
        there.set_slider(0, 55);
        CHECK(there.state().changed);
    }
    CHECK_NEAR(p.turn("KneeL").bend, 0, 1.0f);
    const auto knee = [&] {
        float bend = -1;
        photo.surface()->in_view([&] {
            if (const auto* mine = r::hand_pose()) bend = mine->turn(mine->rig().find("KneeL")).bend;
        }, false);
        return bend;
    };
    CHECK_NEAR(knee(), 55, 0.6f);
    // The same subject made anew (another dye) keeps the pose; a move from the list ends it.
    p.view->set_model(bendable_model(), true);
    photo.poll();
    CHECK(photo.surface()->model() == p.view->model());
    CHECK_NEAR(knee(), 55, 0.6f);
    photo.pick_pose(0);
    CHECK(!photo.by_hand());
    CHECK_EQ(photo.pose_name(), std::string("Rest pose"));
}
