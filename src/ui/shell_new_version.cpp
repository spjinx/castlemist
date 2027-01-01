/// @file
/// @brief The notice of a new version (castlemist/ui/shell_new_version.h).

#include "castlemist/ui/shell_new_version.h"

#include "castlemist/ui/shell_bridge.h"
#include "detail/app_state.h"

#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <ctime>
#include <thread>

#include <nlohmann/json.hpp>

namespace castlemist::ui::shell {
namespace {

// The settings (HKCU\Software\castlemist, ui_prefs.cpp).
const wchar_t* const kOnPref = L"NewVersionNotice";              // 0 = off; none = on
const wchar_t* const kCheckedPref = L"NewVersionChecked";        // the last check, Unix seconds
const wchar_t* const kFoundPref = L"NewVersionFound";            // the newest release known, "0.6.4"
const wchar_t* const kPagePref = L"NewVersionPage";              // its page
const wchar_t* const kDismissedPref = L"NewVersionDismissed";    // the last one closed with the X

constexpr uint32_t kDay = 24 * 60 * 60;
constexpr uint32_t kQuietStart = 20;   ///< seconds after the start before the day's check
constexpr uint32_t kLookEvery = 60;    ///< seconds between two looks at the clock

/// Variables a user may have set, or that the program sets itself; any other GW2_* or
/// CASTLEMIST_* one belongs to a test or a check.
constexpr std::string_view kUserVariables[] = {
    "GW2_API_KEY", "GW2_BINK_DLL", "CASTLEMIST_PLAIN_KEYS", "CASTLEMIST_SHELL", "CASTLEMIST_SHELL_GPU_FAILED",
};

std::atomic<int> g_requests{0};

character::HttpResponse ask_github() {
    character::HttpRules rules;
    rules.agent = "Castlemist";
    rules.timeout_ms = 5000;
    rules.total_ms = 15000;
    rules.max_body = kLongestVersionAnswer;
    rules.anonymous = true;
    return character::WinHttpClient(rules).get(kNewVersionUrl, {});
}

} // namespace

std::vector<std::string> environment_names() {
    std::vector<std::string> names;
    wchar_t* const block = GetEnvironmentStringsW();
    if (!block) return {"GW2_"};   // unknown: as if one were set
    for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
        const std::wstring_view line(p);
        names.push_back(wide_to_utf8(std::wstring(line.substr(0, line.find(L'=', 1)))));
    }
    FreeEnvironmentStringsW(block);
    return names;
}

std::optional<VersionNumber> parse_version(std::string_view text) {
    if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) text.remove_prefix(1);
    VersionNumber v{};
    size_t parts = 0;
    for (;;) {
        size_t digits = 0;
        uint32_t n = 0;
        while (digits < text.size() && text[digits] >= '0' && text[digits] <= '9') {
            if (digits == 6) return std::nullopt;
            n = n * 10 + static_cast<uint32_t>(text[digits++] - '0');
        }
        if (digits == 0 || parts == v.size()) return std::nullopt;
        v[parts++] = n;
        text.remove_prefix(digits);
        if (text.empty()) break;
        if (text[0] != '.') return std::nullopt;
        text.remove_prefix(1);
    }
    return parts >= 2 ? std::optional(v) : std::nullopt;
}

std::string version_text(const VersionNumber& v) {
    std::string s = std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]);
    return v[3] ? s + "." + std::to_string(v[3]) : s;
}

bool release_page_ok(std::string_view url) {
    const std::string_view base = kReleasePages;
    if (url.size() <= base.size() || url.size() > base.size() + 100 || url.substr(0, base.size()) != base) return false;
    const std::string_view rest = url.substr(base.size());
    return rest.find("..") == rest.npos && std::all_of(rest.begin(), rest.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == '/';
    });
}

VersionReply read_version_answer(const character::HttpResponse& reply, const VersionNumber& own) {
    if (reply.status != 200 || reply.body.size() > kLongestVersionAnswer) return {};
    const nlohmann::json j = nlohmann::json::parse(reply.body, nullptr, /*allow_exceptions=*/false);
    if (!j.is_object()) return {};
    const auto text = [&](const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    const auto is_false = [&](const char* key) {
        const auto it = j.find(key);
        return it != j.end() && it->is_boolean() && !it->get<bool>();
    };
    // "latest" is never a draft or a pre-release: one that says so is not to go by.
    if (!is_false("draft") || !is_false("prerelease")) return {};
    const auto number = parse_version(text("tag_name"));
    const std::string page = text("html_url");
    if (!number || !release_page_ok(page)) return {};
    if (*number <= own) return {VersionAnswer::Newest, {}, {}};
    return {VersionAnswer::Newer, *number, page};
}

bool new_version_check_due(std::optional<uint32_t> last, uint32_t now) {
    if (!last) return true;
    // A clock set back by more than a day must not stop the checks for good.
    return (now >= *last ? now - *last : *last - now) >= kDay;
}

bool new_version_may_ask(bool window, const std::vector<std::string>& environment) {
    if (!window) return false;
    return std::none_of(environment.begin(), environment.end(), [](std::string name) {
        for (char& c : name) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (!name.starts_with("GW2_") && !name.starts_with("CASTLEMIST_")) return false;
        return std::find(std::begin(kUserVariables), std::end(kUserVariables), name) == std::end(kUserVariables);
    });
}

bool app_may_go_online() {
    const HWND core = core_window();   // the browser window's child; none in any other program
    const HWND top = core ? GetAncestor(core, GA_ROOT) : nullptr;
    return new_version_may_ask(top && top != core && IsWindowVisible(top), environment_names());
}

bool run_online_work(std::function<void()> work) {
    ++g_requests;
    try {
        std::thread([work = std::move(work)]() mutable {
            work();
            work = nullptr;
            --g_requests;
        }).detach();
        return true;
    } catch (const std::exception&) {
        --g_requests;
        return false;
    }
}

NewVersionHost app_new_version_host() {
    NewVersionHost h;
    h.now = [] { return static_cast<uint32_t>(std::time(nullptr)); };
    h.read_number = [](const wchar_t* name) -> std::optional<uint32_t> { return read_ui_pref_dword(name); };
    h.write_number = [](const wchar_t* name, uint32_t v) { write_ui_pref_dword(name, v); };
    h.read_text = [](const wchar_t* name) { return wide_to_utf8(read_ui_pref_string(name)); };
    h.write_text = [](const wchar_t* name, const std::string& v) { write_ui_pref_string(name, utf8_to_wide(v)); };
    h.may_ask = app_may_go_online;
    h.ask = ask_github;
    h.run = run_online_work;
    h.open_page = [](const std::string& url) {
        ShellExecuteW(nullptr, L"open", utf8_to_wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    };
    return h;
}

bool new_version_idle() { return g_requests == 0; }

// -------------------------------------------------------------- the notice --

struct NewVersionNotice::Job {
    character::HttpResponse reply;   ///< read once done is set
    std::atomic<bool> done{false};
};

NewVersionNotice::NewVersionNotice(std::string_view own_version, NewVersionHost host)
    : own_(parse_version(own_version)), host_(std::move(host)), started_(host_.now()) {
    state_.on = host_.read_number(kOnPref).value_or(1) != 0;
    refresh_line();
}

/// The line, from what is saved: a release found earlier shows again after a restart,
/// without asking.
void NewVersionNotice::refresh_line() {
    state_.version.clear();
    page_.clear();
    const auto found = parse_version(host_.read_text(kFoundPref));
    const std::string page = host_.read_text(kPagePref);
    if (!own_ || !found || *found <= *own_ || !release_page_ok(page)) return;
    page_ = page;
    const auto dismissed = parse_version(host_.read_text(kDismissedPref));
    if (state_.on && !(dismissed && *found <= *dismissed)) state_.version = version_text(*found);
}

bool NewVersionNotice::start() {
    if (job_ || !state_.on || !own_ || !host_.may_ask()) return false;
    // Before the request: one that fails, or never ends, counts for the day too.
    host_.write_number(kCheckedPref, host_.now());
    auto job = std::make_shared<Job>();
    const bool runs = host_.run([job, ask = host_.ask] {
        try {
            job->reply = ask();
        } catch (const std::exception&) {
            job->reply = {};
        }
        job->done = true;
    });
    if (runs) job_ = std::move(job);
    return runs;
}

void NewVersionNotice::tick(bool idle) {
    if (job_) {
        if (!job_->done) return;
        const VersionReply reply = read_version_answer(job_->reply, *own_);
        job_.reset();
        take(reply);
        return;
    }
    if (!idle || !state_.on) return;
    const uint32_t now = host_.now();
    if (now - started_ < kQuietStart || now - looked_ < kLookEvery) return;
    looked_ = now;
    if (new_version_check_due(host_.read_number(kCheckedPref), now)) start();
}

void NewVersionNotice::take(const VersionReply& reply) {
    const bool by_hand = asked_by_hand_;
    asked_by_hand_ = false;
    state_.checking = false;
    if (!state_.on) return;   // switched off while the request was out
    if (reply.answer == VersionAnswer::Newer) {
        host_.write_text(kFoundPref, version_text(reply.number));
        host_.write_text(kPagePref, reply.page);
    } else if (reply.answer == VersionAnswer::Newest && !host_.read_text(kFoundPref).empty()) {
        host_.write_text(kFoundPref, "");   // taken back, or installed since
        host_.write_text(kPagePref, "");
    }
    refresh_line();
    if (!by_hand) return;
    state_.answer_newer = reply.answer == VersionAnswer::Newer;
    state_.answer = state_.answer_newer                          ? version_text(reply.number) + " is out."
                    : reply.answer == VersionAnswer::Newest ? "You have the newest version."
                                                                 : "Could not check.";
}

void NewVersionNotice::set_on(bool on) {
    if (on == state_.on) return;
    host_.write_number(kOnPref, on ? 1 : 0);
    state_.on = on;
    state_.checking = asked_by_hand_ = false;
    state_.answer.clear();
    state_.answer_newer = false;
    refresh_line();
}

void NewVersionNotice::check_now() {
    if (!state_.on || state_.checking) return;
    state_.answer_newer = false;
    // The day's own check may be under way: its answer will do.
    if (!job_ && !start()) {
        state_.answer = "Could not check.";
        return;
    }
    asked_by_hand_ = state_.checking = true;
    state_.answer = "Checking...";
}

void NewVersionNotice::open_page() {
    if (release_page_ok(page_)) host_.open_page(page_);
}

void NewVersionNotice::dismiss() {
    if (state_.version.empty()) return;
    host_.write_text(kDismissedPref, state_.version);
    state_.version.clear();
}

} // namespace castlemist::ui::shell
