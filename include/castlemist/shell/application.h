/// @file
/// @brief The browser shell's entry point: castlemist.exe's main window when the
///        build has Slint (CASTLEMIST_SLINT_SHELL).
/// @ingroup shell
///
/// The shell is the top layer. It presents the archive as a categorised browser
/// (tree, list, preview, status bar) and embeds the classic window for every
/// preview, tool and dialog; it reaches the classic application only through
/// castlemist/ui/shell_bridge.h. See docs/superpowers/plans/2026-12-18-slint-shell.md.

#pragma once

#include <windows.h>

namespace castlemist::shell {

/// @brief Opens the shell's window and runs its event loop.
///
/// The caller decides between this and castlemist::ui::run (src/app/main.cpp:
/// --classic, CASTLEMIST_SHELL=classic and the GW2_* debug hooks open the classic
/// window).
///
/// @param instance     The `HINSTANCE` handed to `WinMain`.
/// @param show_command The `nCmdShow` handed to `WinMain`.
/// @return The process exit code.
int run(HINSTANCE instance, int show_command);

} // namespace castlemist::shell
