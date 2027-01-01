/// @file
/// @brief The Inspect panel's Rider part (shell_riders.h).

#include "shell_riders.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "castlemist/ui/shell_controls.h"

#include <string_view>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

} // namespace

ModelRiderPanel::ModelRiderPanel(App& app) : app_(app) {
    const auto& v = app_.ui->global<ModelRiderView>();
    // The menu runs its own message loop: not from inside Slint's event.
    v.on_who_open([app = &app_, this](float x, float y) {
        slint::invoke_from_event_loop([app, this, x, y] {
            if (app->core_ready && !app->quitting) open_menu(x, y);
        });
    });
    v.on_seats([this](bool all) { set_all_seats(all); });
}

cm::RiderSession& ModelRiderPanel::session() {
    const std::string path = to_utf8(cm::archive_path());
    if (!session_ || path != dat_path_) {
        const cm::RiderState was = session_ ? session_->state() : cm::RiderState{};
        session_.reset();
        session_ = std::make_unique<cm::RiderSession>(path);
        session_->set_all_seats(was.all_seats);
        dat_path_ = path;
    }
    return *session_;
}

void ModelRiderPanel::refresh() {
    cm::RiderSession& s = session();
    s.refresh([this](int clip) {
        cm::control_set(cm::Control::AnimClip, clip + 1, true);   // item 0 is the rest pose
        if (!cm::control_state(cm::Control::AnimPlay).checked) cm::control_click(cm::Control::AnimPlay);
        app_.refresh_controls();
    });
    if (s.state() == seen_) return;
    seen_ = s.state();
    const auto& v = app_.ui->global<ModelRiderView>();
    v.set_offered(seen_.offered);
    v.set_who(ss(seen_.who ? cm::rider_choice_label(seen_.who) : std::string()));
    v.set_seats_known(seen_.who != 0 && seen_.seats > 1);
    v.set_all_seats(seen_.all_seats);
    v.set_busy(seen_.busy);
    v.set_note(ss(seen_.note));
}

void ModelRiderPanel::pick(int who) {
    session().pick(who);
    refresh();
}

void ModelRiderPanel::set_all_seats(bool all) {
    session().set_all_seats(all);
    refresh();
}

void ModelRiderPanel::open_menu(float x, float y) {
    HMENU menu = CreatePopupMenu();
    for (int i = 0; i < cm::kRiderChoices; ++i) {
        if (i == static_cast<int>(cm::RiderWho::First)) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (seen_.who == i ? MF_CHECKED : 0), static_cast<UINT_PTR>(i) + 1,
                    to_wide(cm::rider_choice_label(i)).c_str());
    }
    const POINT p = app_.to_screen(x, y);
    const UINT_PTR got = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (got) pick(static_cast<int>(got) - 1);
}

} // namespace castlemist::shell
