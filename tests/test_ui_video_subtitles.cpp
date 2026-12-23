/// @file
/// @brief The video player's subtitle switch and band (src/ui/detail/video_subtitles.h,
///        src/ui/video_ui.cpp): no archive, no Bink runtime.

#include "test_framework.h"

#include "detail/app_state.h"

#include <fstream>
#include <iterator>
#include <memory>
#include <string>

using namespace castlemist::ui;
using castlemist::extract::MovieSubtitles;
using Search = VideoSubtitles::Search;

namespace {

MovieSubtitles found(size_t lines, size_t locked = 0, size_t missing = 0) {
    MovieSubtitles m;
    for (size_t i = 0; i < lines; ++i)
        m.lines.push_back(SubtitleLine{double(i), double(i) + 0.5, 0, L"line " + std::to_wstring(i)});
    m.locked = locked;
    m.missing = missing;
    return m;
}

/// The preview pane and the band over it, as hidden windows.
struct Player {
    std::unique_ptr<AppState> app = std::make_unique<AppState>();
    Player() {
        app->hwnd_preview = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, nullptr, nullptr);
        app->hwnd_video_subtitle = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_CENTER | SS_NOPREFIX, 0, 0, 0, 0,
                                                   app->hwnd_preview, nullptr, nullptr, nullptr);
        app->hwnd_video_subs = CreateWindowExW(0, L"BUTTON", L"Subs", WS_CHILD | BS_AUTOCHECKBOX, 0, 0, 0, 0,
                                               app->hwnd_preview, nullptr, nullptr, nullptr);
        app->hwnd_video_seek = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 0, 0, app->hwnd_preview, nullptr, nullptr, nullptr);
        bind_app_state(app.get());
    }
    ~Player() {
        bind_app_state(nullptr);
        DestroyWindow(app->hwnd_preview);
    }
    bool band_shown() const { return (GetWindowLongW(app->hwnd_video_subtitle, GWL_STYLE) & WS_VISIBLE) != 0; }
    void deliver(uint64_t generation, MovieSubtitles m) {
        auto r = std::make_unique<VideoSubtitlesResult>();
        r->generation = generation;
        r->found = std::move(m);
        on_video_subtitles_done(reinterpret_cast<LPARAM>(r.release()));
    }
};

} // namespace

CM_TEST(video_subtitles, the_switch_is_on_only_when_there_is_something_to_read) {
    VideoSubtitles v;
    CHECK_FALSE(v.view().enabled);
    CHECK_FALSE(v.view().checked);
    CHECK(v.view().note.empty());

    auto after = [&v](MovieSubtitles m) {
        const uint64_t g = v.begin();
        CHECK_FALSE(v.view().enabled);  // searching: not on yet
        CHECK_FALSE(v.view().checked);
        CHECK(v.view().note == L"Finding subtitles...");
        CHECK(v.settle(g, std::move(m)));
        return v.view();
    };
    SubtitleSwitch s = after(found(3));
    CHECK(s.enabled && s.checked && s.note.empty());
    s = after(found(0));
    CHECK(!s.enabled && !s.checked && s.note == L"No subtitles");
    s = after(found(0, 4));
    CHECK(!s.enabled && !s.checked && s.note == L"Subtitles locked: no text key");
    CHECK(v.text_at(0.1).empty());
    s = after(found(0, 0, 2));
    CHECK(!s.enabled && !s.checked && s.note == L"Subtitle text not found");
    s = after(found(2, 1));
    CHECK(s.enabled && s.checked && s.note == L"Some lines are locked");
    MovieSubtitles failed;
    failed.complete = false;
    s = after(std::move(failed));
    CHECK(!s.enabled && !s.checked && s.note == L"Subtitles did not load");
    v.decline(Search::NoIndex);
    CHECK(!v.view().enabled && v.view().note == L"Subtitles need the index");
    v.decline(Search::LooseFile);
    CHECK(!v.view().enabled && v.view().note == L"No subtitles for a loose file");
}

CM_TEST(video_subtitles, switching_off_lasts_and_never_shows_on_an_empty_video) {
    VideoSubtitles v;
    v.settle(v.begin(), found(2));
    CHECK(v.text_at(1.2) == L"line 1");
    v.want(false);
    CHECK(v.view().enabled);
    CHECK_FALSE(v.view().checked);
    CHECK(v.text_at(1.2).empty());
    v.settle(v.begin(), found(2));  // the next video
    CHECK_FALSE(v.view().checked);
    v.want(true);
    CHECK(v.view().checked);
    v.settle(v.begin(), found(0));
    CHECK_FALSE(v.view().checked);
}

CM_TEST(video_subtitles, a_late_result_never_lands_on_another_video) {
    VideoSubtitles v;
    const uint64_t first = v.begin();
    const uint64_t second = v.begin();
    CHECK(second > first);
    CHECK_FALSE(v.settle(first, found(5)));
    CHECK(v.found().lines.empty());
    CHECK(v.settle(second, found(1)));
    CHECK_FALSE(v.settle(second, found(9)));  // once
    CHECK_EQ(v.found().lines.size(), size_t{1});
    const uint64_t third = v.begin();
    v.reset();  // closed
    CHECK_FALSE(v.settle(third, found(5)));
    CHECK(v.text_at(0.1).empty());
}

// With no video open nothing is drawn, whatever arrives; closing takes the band away.
CM_TEST(video_subtitles, nothing_is_drawn_once_the_player_is_closed) {
    Player p;
    const uint64_t g = p.app->video_subs.begin();
    p.app->video_sub_shown = L"left over";
    SetWindowTextW(p.app->hwnd_video_subtitle, L"left over");
    ShowWindow(p.app->hwnd_video_subtitle, SW_SHOWNA);
    CHECK(p.band_shown());
    stop_video();
    CHECK_FALSE(p.band_shown());
    CHECK_EQ(GetWindowTextLengthW(p.app->hwnd_video_subtitle), 0);
    p.deliver(g, found(3));
    CHECK(p.app->video_subs.found().lines.empty());
    CHECK_FALSE(p.band_shown());
    request_video_subtitles();  // as after loading string keys, with no movie open
    CHECK(p.app->video_subs.view().note.empty());
    CHECK_FALSE(p.band_shown());
}

// The classic button, which the shell mirrors, is greyed out and unchecked with no lines.
CM_TEST(video_subtitles, the_button_follows_the_result) {
    Player p;
    p.deliver(p.app->video_subs.begin(), found(3));
    CHECK(IsWindowEnabled(p.app->hwnd_video_subs));
    CHECK_EQ(SendMessageW(p.app->hwnd_video_subs, BM_GETCHECK, 0, 0), LRESULT{BST_CHECKED});
    p.deliver(p.app->video_subs.begin(), found(0));
    CHECK_FALSE(IsWindowEnabled(p.app->hwnd_video_subs));
    CHECK_EQ(SendMessageW(p.app->hwnd_video_subs, BM_GETCHECK, 0, 0), LRESULT{BST_UNCHECKED});
    CHECK_FALSE(p.band_shown());  // no video is open here
}

// A long line wraps inside the pane instead of being cut off.
CM_TEST(video_subtitles, a_long_line_wraps) {
    Player p;
    auto band = [&p](const std::wstring& text) {
        p.app->video_sub_shown = text;
        layout_video_subtitle();
        RECT r{};
        GetClientRect(p.app->hwnd_video_subtitle, &r);
        return r;
    };
    const RECT one = band(L"Commander.");
    std::wstring text;
    for (int i = 0; i < 30; ++i) text += L"strategy ";
    const RECT many = band(text);
    CHECK(many.right <= 400);
    CHECK(many.bottom >= 3 * one.bottom);
}

// The shell's button takes its state and its words from the classic one.
CM_TEST(video_subtitles, the_shell_button_shows_the_reason) {
    std::ifstream in(std::string(CM_SHELL_UI_DIR) + "/viewer.slint", std::ios::binary);
    const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const size_t at = src.find("glyph: VGlyph.subtitles;");
    CHECK(at != std::string::npos);
    const std::string line = src.substr(at, src.find('\n', at) - at);
    // Beside the button when the bar has room, and always as its tip.
    CHECK(line.find("text: root.narrow ? \"\" : root.controls[Ctl.video-subs].text;") != std::string::npos);
    CHECK(line.find("tip: root.controls[Ctl.video-subs].text == \"\" ? \"Subtitles\" : root.controls[Ctl.video-subs].text;") != std::string::npos);
    CHECK(line.find("enabled: root.controls[Ctl.video-subs].enabled;") != std::string::npos);
}
