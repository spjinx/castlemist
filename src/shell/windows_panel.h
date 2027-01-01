/// @file
/// @brief The hotbar under the menus and the start page with all windows
///        (ui/windows.slint) over castlemist/ui/shell_windows.h and castlemist/ui/hotbar.h.

#pragma once

#include <memory>
#include <string>
#include <string_view>

namespace castlemist::shell {

class App;

/// UI thread.
class WindowsPanel {
public:
    explicit WindowsPanel(App& app);
    ~WindowsPanel();
    /// From App::pulse(): is a Gw2.dat open?
    void tick();
    /// Help > All windows.
    void show_page();
    /// A file or a material shows in its place.
    void leave_page();
    /// View > Show the hotbar.
    void toggle_bar();
    /// Open a window from the hotbar or its card: one that is open already comes to the front.
    void open(std::string_view id);

private:
    struct Impl;
    std::unique_ptr<Impl> i_;
};

/// CASTLEMIST_SHELL_MENUS_TOUR=<dir>: writes a PNG of the menus, the hotbar and the start page
/// in several themes and sizes into <dir> with menus.txt, and closes the application
/// (shell_menus_tour.cpp).
std::shared_ptr<void> make_menus_tour(App& app, const std::string& dir);

/// CASTLEMIST_SHELL_ARCHIVE_TOUR=<dir>: opens eight tools, then the archive that
/// CASTLEMIST_SHELL_TOUR_SECOND names, then the first one again. Writes PNGs and archives.txt
/// into <dir> and closes the application (shell_archive_tour.cpp).
std::shared_ptr<void> make_archive_tour(App& app, const std::string& dir);

/// CASTLEMIST_SHELL_LONG_TOUR=<dir>: does what <dir>/plan.txt says and writes long-tour.txt with what the
/// program holds after each part, then closes the application (shell_long_tour.cpp).
std::shared_ptr<void> make_long_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
