/// @file
/// @brief The animation strip's speed and sounds (shell_model_play.h).

#include "shell_model_play.h"

#include "shell_app.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_model_info.h"

#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }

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
    v.on_volume_moved([this](int volume) {
        cm::set_model_sound_volume(volume);
        refresh();
    });
}

void ModelPlayPanel::refresh() {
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

} // namespace castlemist::shell
