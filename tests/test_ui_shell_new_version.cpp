/// @file
/// @brief Tests for the notice of a new version (castlemist/ui/shell_new_version.h): what
///        an answer means, when a request may go out at all, once a day, the X, the switch.
///
/// Every answer here is made up and the settings live in memory: nothing goes online and
/// nothing of the user's is read or written.

#include "test_framework.h"

#include "detail/app_state.h"

#include "castlemist/ui/shell_new_version.h"

#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
using castlemist::character::HttpResponse;
using shell::VersionAnswer;

namespace {

const shell::VersionNumber kOwn{0, 6, 3, 0};

std::string answer(const std::string& tag, const std::string& more = R"("draft":false,"prerelease":false)") {
    return R"({"tag_name":")" + tag + R"(","html_url":"https://github.com/spjinx/castlemist/releases/tag/)" + tag +
           R"(","name":"<b>Get it now!</b>","body":"anything",)" + more + "}";
}
VersionAnswer meaning(const std::string& body, int status = 200) {
    return shell::read_version_answer({status, body, ""}, kOwn).answer;
}

/// A notice with a clock, settings, an answer and a worker of its own.
struct Fixture {
    uint32_t now = 1800000000;
    std::map<std::wstring, uint32_t> numbers;
    std::map<std::wstring, std::string> texts;
    bool allowed = true;
    bool late = false;                             ///< requests wait for finish()
    bool offline = false;                          ///< the request throws
    HttpResponse reply{200, answer("v0.6.4"), ""};
    int requests = 0;
    std::vector<std::function<void()>> waiting;
    std::vector<std::string> opened;

    shell::NewVersionHost host() {
        shell::NewVersionHost h;
        h.now = [this] { return now; };
        h.read_number = [this](const wchar_t* n) -> std::optional<uint32_t> {
            const auto it = numbers.find(n);
            return it == numbers.end() ? std::nullopt : std::optional(it->second);
        };
        h.write_number = [this](const wchar_t* n, uint32_t v) { numbers[n] = v; };
        h.read_text = [this](const wchar_t* n) { return texts[n]; };
        h.write_text = [this](const wchar_t* n, const std::string& v) { texts[n] = v; };
        h.may_ask = [this] { return allowed; };
        h.ask = [this] {
            ++requests;
            if (offline) throw std::runtime_error("no network");
            return reply;
        };
        h.run = [this](std::function<void()> work) {
            if (late) waiting.push_back(std::move(work));
            else work();
            return true;
        };
        h.open_page = [this](const std::string& url) { opened.push_back(url); };
        return h;
    }
    void finish() {
        for (auto& w : waiting) w();
        waiting.clear();
    }
    shell::NewVersionNotice notice(const char* own = "0.6.3") { return {own, host()}; }
    /// Past the quiet start, with the answer taken.
    void settle(shell::NewVersionNotice& n) {
        now += 120;
        n.tick(true);
        n.tick(true);
    }
};

} // namespace

CM_TEST(shell_new_version, versions_compare_as_numbers) {
    const auto v = [](const char* s) { return shell::parse_version(s); };
    CHECK(v("0.10") > v("0.9"));
    CHECK(v("v0.10.0") > v("0.9.12"));
    CHECK(v("1.0") > v("0.99.99"));
    CHECK(v("v0.6.4") == v("0.6.4"));
    CHECK(v("0.6") == v("0.6.0"));
    CHECK(v("0.6.3.1") > v("0.6.3"));
    for (const char* bad : {"", "v", "6", "0.6.4-beta", "0.6.", ".6", "0..6", "0.6.4 ", "vv0.6", "0.6.4.1.2", "0.1234567", "-1.0", "unknown"})
        CHECK(!v(bad));
    CHECK_EQ(shell::version_text(*v("v0.7")), std::string("0.7.0"));
    CHECK_EQ(shell::version_text(*v("0.6.3.1")), std::string("0.6.3.1"));
}

CM_TEST(shell_new_version, only_a_newer_finished_release_is_newer) {
    CHECK(meaning(answer("v0.6.4")) == VersionAnswer::Newer);
    CHECK(meaning(answer("v0.10.0")) == VersionAnswer::Newer);
    CHECK(meaning(answer("v0.6.3")) == VersionAnswer::Newest);
    CHECK(meaning(answer("v0.6.2")) == VersionAnswer::Newest);
    CHECK(meaning(answer("v0.7.0", R"("draft":true,"prerelease":false)")) == VersionAnswer::Unknown);
    CHECK(meaning(answer("v0.7.0", R"("draft":false,"prerelease":true)")) == VersionAnswer::Unknown);
    CHECK(meaning(answer("v0.7.0", R"("draft":false)")) == VersionAnswer::Unknown);
    CHECK(meaning(answer("v0.7.0", R"("draft":"false","prerelease":0)")) == VersionAnswer::Unknown);
    CHECK(meaning(answer("v0.7.0-rc1")) == VersionAnswer::Unknown);
}

CM_TEST(shell_new_version, odd_answers_mean_nothing) {
    for (const std::string& body : {std::string(), std::string("{"), std::string("[]"), std::string("null"), std::string("<html>"),
                                    std::string("{\"tag_name\":7}"), answer("v0.6.4").substr(0, 60), std::string(1 << 20, '['),
                                    std::string("{\"tag_name\":\"\xff\xfe\"}")})
        CHECK(meaning(body) == VersionAnswer::Unknown);
    const std::string padding(shell::kLongestVersionAnswer, ' ');
    CHECK(meaning(answer("v0.6.4") + padding.substr(1000)) == VersionAnswer::Newer);
    CHECK(meaning(answer("v0.6.4") + padding) == VersionAnswer::Unknown);   // huge
    for (const int status : {0, 204, 301, 302, 403, 404, 429, 500}) CHECK(meaning(answer("v0.6.4"), status) == VersionAnswer::Unknown);
}

CM_TEST(shell_new_version, only_the_projects_own_release_pages_open) {
    CHECK(shell::release_page_ok("https://github.com/spjinx/castlemist/releases/tag/v0.6.4"));
    for (const char* bad : {"", "https://github.com/spjinx/castlemist/releases/", "http://github.com/spjinx/castlemist/releases/tag/v1",
                            "https://github.com.evil.example/spjinx/castlemist/releases/tag/v1", "https://evil.example/spjinx/castlemist/releases/tag/v1",
                            "https://github.com/someone/castlemist/releases/tag/v1", "https://github.com/spjinx/castlemist/releases/../../../x",
                            "https://github.com/spjinx/castlemist/releases/tag/v1?x=1", "https://github.com/spjinx/castlemist/releases/tag/v1#x",
                            "https://github.com/spjinx/castlemist/releases/tag/%2e%2e", "https://github.com/spjinx/castlemist/releases/tag/v1 \"calc\"",
                            "file:///C:/Windows/notepad.exe"})
        CHECK(!shell::release_page_ok(bad));
    CHECK(!shell::release_page_ok(std::string(shell::kReleasePages) + std::string(200, 'a')));
    // A newer version with another address is no answer at all.
    const std::string wrong = R"({"tag_name":"v0.6.4","html_url":"https://evil.example/releases/tag/v0.6.4","draft":false,"prerelease":false})";
    CHECK(meaning(wrong) == VersionAnswer::Unknown);
}

CM_TEST(shell_new_version, no_request_from_tests_headless_runs_or_other_programs) {
    CHECK(shell::new_version_may_ask(true, {"PATH", "TEMP", "SLINT_BACKEND", "=C:"}));
    CHECK(!shell::new_version_may_ask(false, {"PATH"}));   // no browser window: the CLI, a test, a headless run
    // A variable for tests, one yet to be made, and in any case.
    for (const char* name : {"GW2_AUTOLOAD", "GW2_MAPWIN", "GW2_TEST_DAT", "GW2_DAT", "CASTLEMIST_KEY_DIR", "CASTLEMIST_SHELL_TOUR",
                             "CASTLEMIST_SHELL_NEW_VERSION_TOUR", "CASTLEMIST_SOMETHING_NEW", "gw2_something_new"})
        CHECK(!shell::new_version_may_ask(true, {"PATH", name}));
    // What users set, and what the program sets itself.
    for (const char* name : {"GW2_API_KEY", "GW2_BINK_DLL", "CASTLEMIST_PLAIN_KEYS", "CASTLEMIST_SHELL_GPU_FAILED"})
        CHECK(shell::new_version_may_ask(true, {"PATH", name}));
    // The program's own rule, in this very process.
    CHECK(!shell::app_new_version_host().may_ask());
    CHECK(shell::new_version_idle());

    Fixture f;
    f.allowed = false;
    auto n = f.notice();
    f.settle(n);
    CHECK_EQ(f.requests, 0);
    CHECK(f.numbers.empty());   // nor does such a run use up the day
    n.check_now();
    CHECK_EQ(f.requests, 0);
    CHECK_EQ(n.state().answer, std::string("Could not check."));
}

CM_TEST(shell_new_version, asks_once_a_day_after_a_quiet_idle_start) {
    Fixture f;
    f.reply.body = answer("v0.6.3");
    {
        auto n = f.notice();
        n.tick(true);
        CHECK_EQ(f.requests, 0);   // just started
        f.now += 60;
        n.tick(false);
        CHECK_EQ(f.requests, 0);   // busy
        n.tick(true);
        CHECK_EQ(f.requests, 1);
        for (int i = 0; i < 23 * 60; ++i) f.now += 60, n.tick(true);
        CHECK_EQ(f.requests, 1);
    }
    {
        auto n = f.notice();   // started again the same day
        f.settle(n);
        CHECK_EQ(f.requests, 1);
        f.now += 60 * 60;
        n.tick(true);
        CHECK_EQ(f.requests, 2);   // the next day, still open
    }
    CHECK(shell::new_version_check_due(std::nullopt, 5));
    CHECK(!shell::new_version_check_due(1000000, 1000000 + 86399));
    CHECK(shell::new_version_check_due(1000000, 1000000 + 86400));
    CHECK(!shell::new_version_check_due(1000000, 999990));   // the clock was set back a little
    CHECK(shell::new_version_check_due(1000000, 500000));    // or by days
}

CM_TEST(shell_new_version, failures_are_silent_and_wait_for_the_next_day) {
    for (const bool offline : {true, false}) {
        Fixture f;
        f.offline = offline;
        f.reply = {403, "rate limit", ""};
        auto n = f.notice();
        f.settle(n);
        f.settle(n);
        f.settle(n);
        CHECK_EQ(f.requests, 1);
        CHECK(n.state() == shell::NewVersionNotice::State{});
        // Asked by hand it says so, in three words.
        n.check_now();
        CHECK(n.state().checking);
        n.tick(false);
        CHECK(!n.state().checking);
        CHECK_EQ(n.state().answer, std::string("Could not check."));
        CHECK(n.state().version.empty());
    }
}

CM_TEST(shell_new_version, the_line_shows_until_the_x_and_never_again) {
    Fixture f;
    {
        auto n = f.notice();
        CHECK(n.state().version.empty());
        f.settle(n);
        CHECK_EQ(n.state().version, std::string("0.6.4"));
        CHECK(n.state().answer.empty());
        n.open_page();
        CHECK_EQ(f.opened.size(), size_t{1});
        CHECK_EQ(f.opened.at(0), std::string("https://github.com/spjinx/castlemist/releases/tag/v0.6.4"));
        CHECK_EQ(n.state().version, std::string("0.6.4"));
    }
    {
        auto n = f.notice();   // the next start: at once, without asking
        CHECK_EQ(n.state().version, std::string("0.6.4"));
        CHECK_EQ(f.requests, 1);
        n.dismiss();
        CHECK(n.state().version.empty());
    }
    auto n = f.notice();
    CHECK(n.state().version.empty());
    f.now += 2 * 86400;
    f.settle(n);
    CHECK_EQ(f.requests, 2);
    CHECK(n.state().version.empty());
    // Check now still answers, and brings no line back.
    n.check_now();
    n.tick(true);
    CHECK_EQ(n.state().answer, std::string("0.6.4 is out."));
    CHECK(n.state().answer_newer);
    CHECK(n.state().version.empty());
    n.open_page();
    CHECK_EQ(f.opened.size(), size_t{2});
    // A later version is a new one.
    f.reply.body = answer("v0.6.10");
    f.now += 2 * 86400;
    f.settle(n);
    CHECK_EQ(n.state().version, std::string("0.6.10"));
}

CM_TEST(shell_new_version, no_line_for_the_same_or_a_newer_build) {
    for (const char* own : {"0.6.4", "0.7.0", "0.6.10"}) {
        Fixture f;
        auto n = f.notice(own);
        f.settle(n);
        CHECK_EQ(f.requests, 1);
        CHECK(n.state().version.empty());
        n.check_now();
        n.tick(true);
        CHECK_EQ(n.state().answer, std::string("You have the newest version."));
        CHECK(!n.state().answer_newer);
    }
    // Updated since the line was saved; and a release that was taken back.
    Fixture f;
    auto old = f.notice();
    f.settle(old);
    CHECK_EQ(old.state().version, std::string("0.6.4"));
    CHECK(f.notice("0.6.4").state().version.empty());
    f.reply.body = answer("v0.6.3");
    f.now += 2 * 86400;
    f.settle(old);
    CHECK(old.state().version.empty());
    CHECK(f.notice().state().version.empty());
    // A program that does not know its own version never asks.
    Fixture g;
    auto unknown = g.notice("unknown");
    g.settle(unknown);
    unknown.check_now();
    CHECK_EQ(g.requests, 0);
}

CM_TEST(shell_new_version, switched_off_nothing_is_asked_or_shown) {
    Fixture f;
    auto n = f.notice();
    CHECK(n.state().on);   // on at first
    f.settle(n);
    CHECK_EQ(n.state().version, std::string("0.6.4"));
    n.set_on(false);
    CHECK(n.state().version.empty());
    n.check_now();
    f.now += 3 * 86400;
    f.settle(n);
    CHECK_EQ(f.requests, 1);
    auto again = f.notice();   // kept
    CHECK(!again.state().on);
    CHECK(again.state().version.empty());
    f.settle(again);
    CHECK_EQ(f.requests, 1);
    again.set_on(true);
    CHECK_EQ(again.state().version, std::string("0.6.4"));
}

CM_TEST(shell_new_version, a_late_answer_after_switching_off_is_dropped) {
    Fixture f;
    f.late = true;
    auto n = f.notice();
    n.check_now();
    n.check_now();   // one at a time
    CHECK(n.state().checking);
    CHECK_EQ(f.waiting.size(), size_t{1});
    n.tick(true);
    CHECK(n.state().checking);
    n.set_on(false);
    CHECK(!n.state().checking);
    f.finish();
    n.tick(true);
    CHECK_EQ(f.requests, 1);
    CHECK(n.state().version.empty());
    CHECK(n.state().answer.empty());
    CHECK(f.texts[L"NewVersionFound"].empty());
}

CM_TEST(shell_new_version, a_spoiled_setting_shows_and_opens_nothing) {
    Fixture f;
    f.texts[L"NewVersionFound"] = "0.9.0";
    f.texts[L"NewVersionPage"] = "https://evil.example/";
    auto n = f.notice();
    CHECK(n.state().version.empty());
    n.open_page();
    CHECK(f.opened.empty());
    f.texts[L"NewVersionFound"] = "soon!";
    f.texts[L"NewVersionPage"] = std::string(shell::kReleasePages) + "tag/v0.9.0";
    CHECK(f.notice().state().version.empty());
}

// Off, an unknown name counts as none: no list waits for an answer that is not asked for.
CM_TEST(names_online, switched_off_a_missing_name_is_not_waited_for) {
    namespace ui = castlemist::ui;
    constexpr uint32_t kItem = 35, kNone = 0xFFFFFFF0;
    const bool was = shell::names_online();
    shell::set_names_online(true, /*save=*/false);
    CHECK(!ui::content_name_copy(kItem, kNone).has_value());
    CHECK(ui::cached_content_name(kItem, kNone) == nullptr);
    shell::set_names_online(false, false);
    CHECK_EQ(ui::content_name_copy(kItem, kNone).value_or("?"), std::string());
    const std::string* none = ui::cached_content_name(kItem, kNone);
    CHECK(none && none->empty());
    shell::set_names_online(was, false);
}
