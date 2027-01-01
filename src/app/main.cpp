/// @file
/// @brief Process entry point.
///
/// Deliberately empty of logic: everything the application does lives in the
/// layers below, so the entry point only chooses the main window.
///
/// With the browser shell built in (CASTLEMIST_SLINT_SHELL, the default) the
/// shell is the main window. The classic window still opens when it is asked for
/// (`--classic`, CASTLEMIST_SHELL=classic, Help > Use the classic window next
/// time) and for every GW2_* headless debug hook, which run in it unchanged.

#include <windows.h>
#include "castlemist/core/end_process.h"
#include "castlemist/core/problem_report.h"

#include "castlemist/ui/application.h"

#if defined(CASTLEMIST_HAVE_SLINT_SHELL)
#include "castlemist/shell/application.h"
#include "castlemist/ui/shell_bridge.h"
#endif

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int show_command) {
    castlemist::report::install_crash_handler();
#if defined(CASTLEMIST_HAVE_SLINT_SHELL)
    namespace bridge = castlemist::ui::shell;
    if (!bridge::headless_hook_requested() && !bridge::classic_requested())
        castlemist::core::end_process(castlemist::shell::run(instance, show_command));
#endif
    castlemist::core::end_process(castlemist::ui::run(instance, show_command));
}
