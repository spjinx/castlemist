/// @file
/// @brief The gentle notice that a new version of Castlemist is out: one line in the main
///        window, one switch in Settings. It only informs: nothing here downloads or
///        installs anything.
/// @ingroup ui
///
/// Once a day at most, a worker asks GitHub's public API for the latest release of
/// kNewVersionRepo. The request says nothing about the user (docs/using/tools/settings.md
/// has it in plain words). No answer, or an odd one, is not mentioned at all; the next day
/// is another try.
///
/// The answer is not trusted: read_version_answer() takes the tag, the page's address and
/// the draft and pre-release marks from it, and the text shown is written from the
/// numbers read, never copied.
///
/// Whether a request may go out at all is decided in one place, new_version_may_ask():
/// only the browser window with a visible window of its own may, and never while a
/// GW2_* or CASTLEMIST_* variable for tests is set. The tests, the command-line programs
/// and the headless runs have no such window.

#pragma once

#include "castlemist/character/http.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::ui::shell {

/// The releases are looked up and shown here, and nowhere else.
inline constexpr const char* kNewVersionUrl = "https://api.github.com/repos/spjinx/castlemist/releases/latest";
inline constexpr const char* kReleasePages = "https://github.com/spjinx/castlemist/releases/";
/// A longer answer is not read (a real one is about 10 KB).
inline constexpr size_t kLongestVersionAnswer = 1024 * 1024;

// ---- pure ----

/// 0.6.4 as numbers; a missing part is 0. Compares as versions do: 0.10 is after 0.9.
using VersionNumber = std::array<uint32_t, 4>;

/// "0.6.4" or "v0.6.4": two to four numbers and nothing else ("0.7-beta" is none).
std::optional<VersionNumber> parse_version(std::string_view text);
/// "0.6.4", with a fourth number only when it is not 0.
std::string version_text(const VersionNumber& v);

/// True for a plain address under kReleasePages.
bool release_page_ok(std::string_view url);

enum class VersionAnswer {
    Unknown,  ///< no answer, or not one to go by
    Newest,   ///< this program is as new as the latest release, or newer
    Newer,    ///< a newer release is out
};
struct VersionReply {
    VersionAnswer answer = VersionAnswer::Unknown;
    VersionNumber number{};  ///< with Newer
    std::string page;        ///< with Newer: its page, release_page_ok()
};
/// What GitHub's answer means for a program of version @p own.
VersionReply read_version_answer(const character::HttpResponse& reply, const VersionNumber& own);

/// True when the last check (Unix seconds; none = never) is a day or more away.
bool new_version_check_due(std::optional<uint32_t> last, uint32_t now);

/// The rule for every request: @p window is the browser window on the screen, and no name
/// in @p environment is one of the GW2_* or CASTLEMIST_* variables that make a run a test.
bool new_version_may_ask(bool window, const std::vector<std::string>& environment);
/// The names of this process's environment variables.
std::vector<std::string> environment_names();

// ---- the notice ----

/// What the notice needs from outside; the tests and the screenshot tour bring their own.
struct NewVersionHost {
    std::function<uint32_t()> now;  ///< Unix seconds
    std::function<std::optional<uint32_t>(const wchar_t* name)> read_number;
    std::function<void(const wchar_t* name, uint32_t value)> write_number;
    std::function<std::string(const wchar_t* name)> read_text;
    std::function<void(const wchar_t* name, const std::string& value)> write_text;
    std::function<bool()> may_ask;                    ///< asked right before every request
    std::function<character::HttpResponse()> ask;     ///< the request; runs inside @p run
    std::function<bool(std::function<void()>)> run;   ///< does the work later, on another thread
    std::function<void(const std::string& url)> open_page;
};
/// The program's own: the saved settings, new_version_may_ask() for this process, GitHub,
/// a worker thread and the browser.
NewVersionHost app_new_version_host();
/// new_version_may_ask() for this process: the one rule for a request nobody clicked for.
bool app_may_go_online();
/// The Settings card's switch for the game names asked for while browsing (content_names.cpp).
/// Off: an unknown name counts as none. Help > Download all game names is asked for by hand.
bool names_online();
void set_names_online(bool on, bool save = true);
/// Does @p work on a thread of its own; false when there is none to be had.
bool run_online_work(std::function<void()> work);
/// False while run_online_work() is at work (shutdown_tail).
bool new_version_idle();

/// UI thread only.
class NewVersionNotice {
public:
    NewVersionNotice(std::string_view own_version, NewVersionHost host);

    struct State {
        bool on = true;            ///< the switch in Settings
        bool checking = false;     ///< Check now waits for its answer
        std::string version;       ///< "0.6.4" while the line in the main window shows, else ""
        std::string answer;        ///< what Check now found, "" before the first
        bool answer_newer = false; ///< the answer has a page to open
        bool operator==(const State&) const = default;
    };
    const State& state() const { return state_; }

    /// A few times a second. Takes an answer that came, and starts the day's check once
    /// the program has run for a while and is @p idle.
    void tick(bool idle);
    void set_on(bool on);   ///< off: no request at all, and no line
    void check_now();       ///< nothing while the switch is off
    void open_page();       ///< the release's page in the browser
    void dismiss();         ///< the X: this version is never mentioned again

private:
    struct Job;
    bool start();
    void take(const VersionReply& reply);
    void refresh_line();

    std::optional<VersionNumber> own_;
    NewVersionHost host_;
    State state_;
    std::shared_ptr<Job> job_;
    bool asked_by_hand_ = false;
    std::string page_;         ///< the known release's page
    uint32_t started_ = 0;     ///< when the program started
    uint32_t looked_ = 0;      ///< when tick() last looked whether a check is due
};

} // namespace castlemist::ui::shell
