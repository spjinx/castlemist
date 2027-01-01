/// @file
/// @brief The skill row over the animation timeline (shell_anim_skill_bar.h).

#include "shell_anim_skill_bar.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"

#include <cmath>
#include <string_view>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

SkillBar::SkillBar(App& app, std::function<double()> now, std::function<void(double)> changed)
    : app_(app), now_(std::move(now)), changed_(std::move(changed)) {
    const auto& v = app_.ui->global<SkillView>();
    v.set_slowest(static_cast<int>(cm::kSlowestAttack * 100));
    v.set_fastest(static_cast<int>(cm::kFastestAttack * 100));
    v.on_mode_selected([this](bool real) { set_real(real); });
    v.on_speed_moved([this](int percent) { set_speed(percent / 100.0); });
    // The menu runs its own message loop: it opens from the event loop, not from the click.
    const std::weak_ptr<bool> alive = alive_;
    v.on_repeat_open([this, alive](float x, float y) {
        slint::invoke_from_event_loop([this, alive, x, y] {
            if (!alive.expired()) open_repeat_menu(x, y);
        });
    });
    v.on_let_go([this] {
        play_.let_go();
        push();
    });
    push();
}

void SkillBar::show(const cm::AnimState& state) {
    play_.set(state.skill);
    push();
}

void SkillBar::hide() {
    if (!play_.has()) return;
    play_.set(nullptr);
    push();
}

void SkillBar::set_real(bool real) {
    const double at = play_.set_on(real, now_());
    push();
    changed_(at);
}

void SkillBar::set_speed(double speed) {
    const double at = play_.set_speed(speed, now_());
    push();
    changed_(at);
}

void SkillBar::set_repeats(int count) {
    const double at = play_.set_repeats(count, now_());
    push();
    changed_(at);
}

void SkillBar::push() {
    const auto& v = app_.ui->global<SkillView>();
    v.set_has(play_.has());
    v.set_real(play_.on() || !play_.has());
    v.set_speed(static_cast<int>(std::lround(play_.speed() * 100)));
    v.set_speed_label(ss(cm::attack_speed_label(play_.speed())));
    v.set_has_repeat(play_.plan().repeats());
    v.set_repeat_label(ss(play_.repeat_label()));
    v.set_holding(play_.holding());
    v.set_facts(ss(play_.facts()));
    v.set_note(ss(play_.note()));
}

void SkillBar::open_repeat_menu(float x, float y) {
    if (!app_.core_ready || app_.quitting) return;
    static const int kCounts[] = {1, 2, 3, 4, 5, 10, 20};
    HMENU menu = CreatePopupMenu();
    for (int n : kCounts)
        AppendMenuW(menu, MF_STRING | (play_.repeats() == n ? MF_CHECKED : 0), static_cast<UINT_PTR>(n),
                    (std::to_wstring(n) + (n == 1 ? L" time" : L" times")).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    constexpr UINT_PTR kHold = 100;
    AppendMenuW(menu, MF_STRING | (play_.repeats() == 0 ? MF_CHECKED : 0), kHold, L"Hold until I let go");
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (pick) set_repeats(pick == kHold ? 0 : static_cast<int>(pick));
}

} // namespace castlemist::shell
