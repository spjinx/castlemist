/// @file
/// @brief Tests for the Character Ripper's state transitions (detail/character_state.h):
///        what the dialog keeps after a characters-list or character fetch succeeds or fails.

#include "test_framework.h"

#include "detail/character_state.h"
#include "detail/posted_result.h"

using namespace castlemist::ui;
namespace ch = castlemist::character;

namespace {

ch::FetchResult result_for(const char* name) {
    ch::FetchResult r;
    r.manifest.name = name;
    return r;
}

} // namespace

CM_TEST(character_state, names_success_adopts_key_and_clears_character) {
    RipperState s;
    s.current = result_for("Old");
    s.names_done("KEY-A", {"One", "Two"}, "");
    CHECK_EQ(s.current_key, std::string("KEY-A"));
    CHECK_EQ(s.names.size(), size_t{2});
    CHECK(!s.current.has_value());
}

CM_TEST(character_state, names_failure_forgets_previous_account) {
    RipperState s;
    s.names_done("KEY-A", {"One"}, "");
    s.current = result_for("One");
    s.names_done("KEY-B", {}, "API key rejected (HTTP 401)");
    CHECK(s.current_key.empty());   // no fetch may pair KEY-A's names with KEY-B
    CHECK(s.names.empty());
    CHECK(!s.current.has_value());
}

CM_TEST(character_state, fetch_failure_drops_previous_character) {
    RipperState s;
    s.names_done("KEY-A", {"A", "B"}, "");
    s.fetch_done(result_for("A"), "");
    CHECK(s.current.has_value());
    s.fetch_done(std::nullopt, "GW2 API error (HTTP 404)");
    CHECK(!s.current.has_value());  // Save must not write A while B is selected
}

CM_TEST(character_state, fetch_success_replaces_character) {
    RipperState s;
    s.fetch_done(result_for("A"), "");
    s.fetch_done(result_for("B"), "");
    CHECK_EQ(s.current->manifest.name, std::string("B"));
}

CM_TEST(character_state, a_new_fetch_forgets_exported_meshes) {
    RipperState s;
    s.fetch_done(result_for("A"), "");
    s.exported_mesh = {{"Coat", 40405u}};
    s.fetch_done(result_for("B"), "");
    CHECK(s.exported_mesh.empty());  // Open model must not jump to A's race mesh for B
    s.exported_mesh = {{"Coat", 40405u}};
    s.names_done("KEY", {"X"}, "");
    CHECK(s.exported_mesh.empty());
}

// ---- R10: a characters-list result carries no key; the UI holds it by request id --------------

CM_TEST(character_state, pending_key_is_taken_once_by_its_request) {
    PendingKey p;
    p.start(7, "SYNTHETIC-KEY-0000");
    CHECK(!p.take(6).has_value());   // a stale result gets nothing
    CHECK_EQ(p.take(7).value_or(""), std::string("SYNTHETIC-KEY-0000"));
    CHECK(p.empty());
    CHECK(!p.take(7).has_value());   // only once
    p.start(8, "");   // a saved key with no text still completes its request (the API then refuses it)
    CHECK(p.take(8).has_value());
}

CM_TEST(character_state, pending_key_cleared_by_close_leaves_nothing_for_a_queued_result) {
    PendingKey p;
    p.start(3, "SYNTHETIC-KEY-1111");
    p.clear();   // the dialog closed before the result was dispatched
    CHECK(p.empty());
    CHECK(!p.take(3).has_value());
    p.start(4, "SYNTHETIC-KEY-2222");
    p.start(5, "SYNTHETIC-KEY-3333");   // a newer request replaces the older key
    CHECK(!p.take(4).has_value());
    CHECK_EQ(p.take(5).value_or(""), std::string("SYNTHETIC-KEY-3333"));
}

namespace {

struct CountedResult {
    static int alive;
    CountedResult() { ++alive; }
    ~CountedResult() { --alive; }
};
int CountedResult::alive = 0;

} // namespace

// Close after post, before dispatch: the queued result is freed by the close, not leaked.
CM_TEST(character_state, close_drains_results_posted_before_dispatch) {
    HWND w = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    CHECK(w != nullptr);
    if (!w) return;
    constexpr UINT kMsg = WM_APP + 77;
    CountedResult::alive = 0;
    for (int i = 0; i < 3; ++i) CHECK(PostMessageW(w, kMsg, 0, reinterpret_cast<LPARAM>(new CountedResult)) != 0);
    CHECK(PostMessageW(w, WM_APP + 78, 0, 0) != 0);   // another message stays queued
    CHECK_EQ(CountedResult::alive, 3);
    CHECK_EQ(drain_posted<CountedResult>(w, kMsg), 3);
    CHECK_EQ(CountedResult::alive, 0);
    MSG m;
    CHECK(PeekMessageW(&m, w, WM_APP + 78, WM_APP + 78, PM_REMOVE) != 0);
    DestroyWindow(w);
}

// The main window asks the program to end, then its child windows drain while they close: the program still ends.
CM_TEST(character_state, draining_keeps_the_end_of_the_program) {
    HWND w = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    CHECK(w != nullptr);
    if (!w) return;
    constexpr UINT kMsg = WM_APP + 77;
    CountedResult::alive = 0;
    CHECK(PostMessageW(w, kMsg, 0, reinterpret_cast<LPARAM>(new CountedResult)) != 0);
    PostQuitMessage(7);
    CHECK_EQ(drain_posted<CountedResult>(w, kMsg), 1);
    CHECK_EQ(drain_posted<CountedResult>(w, kMsg), 0);
    CHECK_EQ(CountedResult::alive, 0);
    MSG m{};
    CHECK(PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE) != 0 && m.message == WM_QUIT);
    CHECK_EQ(m.wParam, WPARAM(7));
    DestroyWindow(w);
}
