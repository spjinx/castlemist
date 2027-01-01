/// @file Local, plain text diagnostics. Never copy a log or a settings store into a report.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::report {

struct Privacy {
    std::vector<std::wstring> app, game, user, names;
};
Privacy privacy(const std::filesystem::path& game_folder = {});
/// The user's own words, without folders, the names of the user and the PC, links, addresses, keys
/// and account names. Other names stay: the window asks to leave them out, and shows all of it.
std::string description(std::wstring_view input, const Privacy& roots);

/// The text of a log that is kept in @p folder, an export for others maybe: @p folder is
/// "<this folder>" in it, and the user's own folder, which has the user's name, "<user folder>".
std::string log_text(std::string_view log, const std::filesystem::path& folder);

// Only categories survive the call. Neither captions nor message text are kept.
void notice(std::wstring_view text, unsigned message_box_flags);
void status(std::wstring_view text);
std::string recent_problems();

std::string system_details(unsigned scale_percent);
std::filesystem::path app_folder();

// The next launch claims the notice once. Reading a report never claims it.
std::filesystem::path crash_folder();
void install_crash_handler();
bool take_crash_notice(const std::filesystem::path& folder);
std::string last_crash(const std::filesystem::path& folder);

} // namespace castlemist::report
