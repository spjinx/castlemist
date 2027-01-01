/// @file
/// @brief The new-version line in the status bar and the Settings card
///        (ui/new_version.slint) over castlemist/ui/shell_new_version.h.

#pragma once

#include <memory>
#include <string>

namespace castlemist::shell {

class App;

/// UI thread.
class NewVersionPanel {
public:
    explicit NewVersionPanel(App& app);
    ~NewVersionPanel();
    /// From App::pulse(): an answer that came, the day's check, what the window shows.
    void tick();
    /// Help > Settings.
    void open_settings();

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

} // namespace castlemist::shell
