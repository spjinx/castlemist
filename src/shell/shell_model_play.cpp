/// @file
/// @brief The animation strip's speed and sounds, and the buttons of photo mode and the pose maker (shell_model_play.h).

#include "shell_model_play.h"

#include "photo_window.h"
#include "pose_window.h"
#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_model_info.h"
#include "castlemist/ui/shell_photo.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

constexpr float kFirstSlope = 20.0f;   // what "Ground" shows when it is first turned on

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

std::string speed_label(float speed) {
    char b[32];
    std::snprintf(b, sizeof b, "%g\xC3\x97", static_cast<double>(speed));
    return b;
}

} // namespace

ModelPlayPanel::ModelPlayPanel(App& app) : app_(app) {
    const auto& v = app_.ui->global<ModelPlayView>();
    // A menu runs its own message loop: open it from the event loop, not from the click.
    v.on_speed_open([app = &app_, this](float x, float y) {
        slint::invoke_from_event_loop([app, this, x, y] {
            if (app->core_ready && !app->quitting) open_speed_menu(x, y);
        });
    });
    v.on_sounds_toggled([this] {
        cm::set_model_sounds(!seen_.on);
        refresh();
    });
    v.on_steps_toggled([this] {
        cm::set_creature_steps(!seen_.steps_on);
        refresh();
    });
    v.on_weapon_drawn([](bool drawn) { cm::draw_shown_weapon(drawn); });
    v.on_volume_moved([this](int volume) {
        cm::set_model_sound_volume(volume);
        refresh();
    });
    v.on_ground_open([app = &app_, this](float x, float y) {
        slint::invoke_from_event_loop([app, this, x, y] {
            if (app->core_ready && !app->quitting) open_ground_menu(x, y);
        });
    });
    app_.ui->global<ModelLookView>().on_toggled([this] {
        cm::set_look_at_camera(!look_.on);
        refresh();
    });
    app_.ui->global<ModelPortraitView>().on_pressed([this] {
        cm::next_portrait();
        refresh();
    });
    app_.ui->global<ModelGroundView>().on_toggled([this] {
        castlemist::extract::SlopedGround g = ground_.ground;
        g.on = !g.on;
        if (g.on && g.slope == 0.0f && g.step == 0.0f) g.slope = kFirstSlope;
        cm::set_ground_under(g);
        refresh();
    });
    app_.ui->global<ModelGroundView>().on_moved([this](int slope, int turn, int step) {
        cm::set_ground_under({true, static_cast<float>(slope), static_cast<float>(turn), static_cast<float>(step)});
        refresh();
    });
    cm::restore_swinging_parts();
    app_.ui->global<ModelSwingView>().on_toggled([this] {
        cm::set_swinging_parts(!swing_.on);
        refresh();
    });
    cm::restore_plant_wind();
    app_.ui->global<ModelWindView>().on_toggled([this] {
        cm::set_plant_wind(!wind_.on);
        refresh();
    });
    app_.ui->global<ModelPhotoView>().on_open([app = &app_] {
        slint::invoke_from_event_loop([app] {
            if (app->core_ready && !app->quitting && cm::viewer_photo_ok()) open_photo_window(app->top, cm::viewer_photo());
        });
    });
    app_.ui->global<ModelPoseView>().on_open([app = &app_] {
        slint::invoke_from_event_loop([app] {
            if (app->core_ready && !app->quitting && cm::viewer_pose_ok()) open_pose_window(app->top, cm::viewer_pose());
        });
    });
}

void ModelPlayPanel::refresh() {
    if (const cm::LookAtCamera look = cm::look_at_camera(); !(look == look_)) {
        look_ = look;
        const auto& l = app_.ui->global<ModelLookView>();
        l.set_ok(look.ok);
        l.set_on(look.on);
        l.set_note(ss(look.note));
    }
    if (const cm::GroundUnder under = cm::ground_under(); !(under == ground_)) {
        ground_ = under;
        const auto& g = app_.ui->global<ModelGroundView>();
        g.set_ok(under.ok);
        g.set_on(under.ground.on);
        g.set_note(ss(under.note));
        g.set_slope(static_cast<int>(under.ground.slope));
        g.set_turn(static_cast<int>(under.ground.turn));
        g.set_step(static_cast<int>(under.ground.step));
    }
    if (const cm::SwingingParts swing = cm::swinging_parts(); !(swing == swing_)) {
        swing_ = swing;
        app_.ui->global<ModelSwingView>().set_ok(swing.ok);
        app_.ui->global<ModelSwingView>().set_on(swing.on);
    }
    if (const cm::PlantWind wind = cm::plant_wind(); !(wind == wind_)) {
        wind_ = wind;
        app_.ui->global<ModelWindView>().set_ok(wind.ok);
        app_.ui->global<ModelWindView>().set_on(wind.on);
    }
    app_.ui->global<ModelPhotoView>().set_ok(cm::viewer_photo_ok());
    if (const cm::ModelPortrait p = cm::portrait_state(); !(p == portrait_)) {
        portrait_ = p;
        const auto& v = app_.ui->global<ModelPortraitView>();
        v.set_shown(p.shown);
        v.set_ok(p.ok);
        v.set_on(p.on);
        v.set_more(p.more);
    }
    app_.ui->global<ModelPoseView>().set_ok(cm::viewer_pose_ok());
    app_.ui->global<ModelPoseView>().set_on(castlemist::render::hand_pose() != nullptr);
    const auto& v = app_.ui->global<ModelPlayView>();
    if (const float speed = cm::model_speed(); speed != speed_) {
        speed_ = speed;
        v.set_speed_label(ss(speed_label(speed)));
    }
    const cm::ModelSoundState s = cm::model_sound_state();
    if (s == seen_) return;
    seen_ = s;
    v.set_has_sounds(s.available);
    v.set_sounds_on(s.on);
    v.set_volume(s.volume);
    v.set_note(ss(s.note));
    v.set_weapon(s.weapon);
    v.set_steps(s.steps);
    v.set_steps_on(s.steps_on);
    v.set_ground(ss(cm::sound_ground_labels()[static_cast<size_t>(std::max(0, cm::sound_ground_row(s.ground)))]));
}

void ModelPlayPanel::open_speed_menu(float x, float y) {
    static const float kSpeeds[] = {0.1f, 0.25f, 0.5f, 1.0f, 2.0f};   // the animation viewer's
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < std::size(kSpeeds); ++i)
        AppendMenuW(menu, MF_STRING | (std::fabs(kSpeeds[i] - cm::model_speed()) < 1e-4f ? MF_CHECKED : 0), i + 1,
                    to_wide(speed_label(kSpeeds[i])).c_str());
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= std::size(kSpeeds)) cm::set_model_speed(kSpeeds[pick - 1]);
    refresh();
}

void ModelPlayPanel::open_ground_menu(float x, float y) {
    const std::vector<std::string> names = cm::sound_ground_labels();
    const int now = cm::sound_ground_row(cm::sound_switches().ground);
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < names.size(); ++i)
        AppendMenuW(menu, MF_STRING | (static_cast<int>(i) == now ? MF_CHECKED : 0), i + 1, to_wide(names[i]).c_str());
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick && pick <= names.size()) cm::set_model_sound_ground(castlemist::extract::character_grounds()[pick - 1].first);
    refresh();
}

} // namespace castlemist::shell
