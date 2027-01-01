/// @file
/// @brief The Inspect panel's Rider part (ModelRiderView in ui/viewer.slint): who sits on the mount
///        or the chair on show.
///
/// UI thread. The riders are castlemist/ui/shell_riders.h's.

#pragma once

#include <memory>
#include <string>

#include "castlemist/ui/shell_riders.h"

namespace castlemist::shell {

class App;

class ModelRiderPanel {
public:
    explicit ModelRiderPanel(App& app);
    /// Ten times a second while an entry is on show.
    void refresh();
    void pick(int who);
    void set_all_seats(bool all);
    bool settled() const { return !session_ || session_->settled(); }

private:
    void open_menu(float x, float y);
    castlemist::ui::shell::RiderSession& session();

    App& app_;
    std::string dat_path_;   ///< of the session: another archive starts a new one
    std::unique_ptr<castlemist::ui::shell::RiderSession> session_;
    castlemist::ui::shell::RiderState seen_;
};

} // namespace castlemist::shell
