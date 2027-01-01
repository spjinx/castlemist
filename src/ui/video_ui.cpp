/// @file
/// @brief The Bink video transport, its subtitles and CINP cinematic clip list.

#include "detail/app_state.h"
#include "detail/film_music.h"
#include "detail/latest_job.h"

#include "castlemist/core/text.h"
#include "castlemist/extract/cinematic_view.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/ui/cinematic_music.h"
#include "castlemist/ui/shell_cinematic.h"

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <cstdio>

namespace castlemist::ui {

// ---------------------------------------------------------------- Bink video

namespace {

// The subtitle search. One worker: it runs only the newest video's, and a search that
// another video has replaced stops at its next file.
LatestJobRunner& subtitle_runner() {
    static LatestJobRunner runner;
    return runner;
}

/// What the scene plays beside the film: the film's own sound does not have it.
shell::FilmMusic& film_music() {
    static shell::FilmMusic music;
    return music;
}

/// What the music's player was told last.
std::vector<castlemist::snd::LoopVoice>& film_voices() {
    static std::vector<castlemist::snd::LoopVoice> voices;
    return voices;
}

/// Starts to read the music of the scene @p cinp (a CINP's bytes) that plays the film @p files.
void open_film_music(const std::vector<uint8_t>& cinp, const std::vector<uint32_t>& files, int sequence) {
    film_voices().clear();
    film_music().music().heard = [](const std::vector<castlemist::snd::LoopVoice>& voices, float) { film_voices() = voices; };
    film_music().open(std::make_shared<const castlemist::extract::CinematicView>(castlemist::extract::read_cinematic(cinp)), files, sequence,
                      g_app->data_gw2.file_info.file_path);
}

/// Puts @p text on the band over the video; "" takes the band away.
void show_video_subtitle(std::wstring text) {
    const HWND band = g_app->hwnd_video_subtitle;
    if (band == nullptr) return;
    if (text != g_app->video_sub_shown) {
        g_app->video_sub_shown = std::move(text);
        SetWindowTextW(band, g_app->video_sub_shown.c_str());
        layout_video_subtitle();
        InvalidateRect(band, nullptr, TRUE);
    }
    ShowWindow(band, g_app->video_sub_shown.empty() ? SW_HIDE : SW_SHOWNA);
}

/// The video on show is closing: its lines, its search and the band go.
void drop_video_subtitles() {
    g_app->video_subs.reset();
    subtitle_runner().cancel(g_app->video_subs.generation());
    show_video_subtitle({});
}

void film_music_step(bool playing) {
    using castlemist::vid::position_seconds;
    const double clock = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    film_music().step({playing, castlemist::vid::finished(), position_seconds(),
                       castlemist::vid::muted() ? 0.0f : static_cast<float>(castlemist::vid::volume()) / 100.0f}, clock);
}

} // namespace

void tick_film_music() { film_music_step(castlemist::vid::playing()); }
void hush_film_music() { film_music_step(false); }

std::string shell::film_music_text() {
    if (film_voices().empty() || film_voices()[0].takes.empty() || !film_voices()[0].takes[0].pcm) return "none";
    const castlemist::snd::LoopVoice& v = film_voices()[0];
    char text[96];
    std::snprintf(text, sizeof text, "%.1f s into a piece of %.1f s, volume %.2f", v.begin, v.takes[0].pcm->seconds(), v.gain);
    return text;
}

// Refreshes the transport row: Play/Pause caption, seek position, "m:ss / m:ss
// (frame N/M)" readout, and the toggle check states.
void update_video_ui(bool reset) {
    if (g_app == nullptr || g_app->hwnd_video_seek == nullptr) {
        return;
    }
    const castlemist::vid::Info& vi = castlemist::vid::info();
    double dur = castlemist::vid::duration_seconds();
    double pos = reset ? 0.0 : castlemist::vid::position_seconds();
    uint32_t frame = reset ? 0 : castlemist::vid::current_frame();

    if (!g_app->video_seek_dragging) {
        int permille = (vi.frames > 1) ? static_cast<int>(static_cast<double>(frame) /
                                                          (vi.frames - 1) * kVideoSeekMax + 0.5)
                                       : 0;
        SendMessageW(g_app->hwnd_video_seek, TBM_SETPOS, TRUE, std::clamp(permille, 0, kVideoSeekMax));
    }

    wchar_t t[96];
    swprintf(t, 96, L"%ls / %ls  (%u/%u)", castlemist::core::format_mmss(pos).c_str(), castlemist::core::format_mmss(dur).c_str(),
             vi.frames ? frame + 1 : 0u, vi.frames);
    SetWindowTextW(g_app->hwnd_video_time, t);

    SetWindowTextW(g_app->hwnd_video_play, castlemist::vid::playing() ? L"❚❚ Pause" : L"▶ Play");
    SendMessageW(g_app->hwnd_video_loop, BM_SETCHECK, castlemist::vid::looping() ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_app->hwnd_video_mute, BM_SETCHECK, castlemist::vid::muted() ? BST_CHECKED : BST_UNCHECKED, 0);

    const SubtitleSwitch subs = g_app->video_subs.view();
    SendMessageW(g_app->hwnd_video_subs, BM_SETCHECK, subs.checked ? BST_CHECKED : BST_UNCHECKED, 0);
    if ((IsWindowEnabled(g_app->hwnd_video_subs) != FALSE) != subs.enabled)
        EnableWindow(g_app->hwnd_video_subs, subs.enabled);
    // Read off the frame on show, so the line follows a pause, a seek and a loop.
    show_video_subtitle(castlemist::vid::is_open() ? g_app->video_subs.text_at(pos) : std::wstring());
}

// Sizes the subtitle band to its line, wrapped, along the bottom of the video. Called
// when the line changes and whenever the preview pane is (re)sized.
void layout_video_subtitle() {
    if (g_app == nullptr || g_app->hwnd_video_subtitle == nullptr || g_app->video_sub_shown.empty()) return;
    RECT rc;
    GetClientRect(g_app->hwnd_preview, &rc);
    const int w = rc.right - rc.left, h = rc.bottom - rc.top;
    const HWND band = g_app->hwnd_video_subtitle;
    RECT text{0, 0, std::max(120, w - 40), 0};
    if (HDC dc = GetDC(band)) {
        const HGDIOBJ font = reinterpret_cast<HGDIOBJ>(SendMessageW(band, WM_GETFONT, 0, 0));
        const HGDIOBJ old = font ? SelectObject(dc, font) : nullptr;
        DrawTextW(dc, g_app->video_sub_shown.c_str(), -1, &text, DT_CALCRECT | DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
        if (old) SelectObject(dc, old);
        ReleaseDC(band, dc);
    }
    const int band_w = static_cast<int>(text.right - text.left) + 16;  // spare room, or the control wraps sooner
    const int band_h = static_cast<int>(text.bottom - text.top);
    MoveWindow(band, (w - band_w) / 2, std::max(0, h - band_h - 14), band_w, band_h, TRUE);
}

// Pushes the freshly decoded Bink frame into the D3D preview surface and paints it.
void present_video_frame() {
    const uint8_t* px = castlemist::vid::frame_bgra();
    if (px == nullptr) {
        return;
    }
    castlemist::gfx::update_video(px, castlemist::vid::frame_pitch());
    castlemist::gfx::render();
}

// Tears down any video the previous entry left playing. Called on every entry
// switch (and on shutdown) -- crucial, because the player decodes straight out of
// ExtractedEntry::decompressed, which is about to be replaced.
// Closes just the stream (keeps the entry's subtitles/clip list), for switching
// between the movies of one cinematic.
void stop_video_stream() {
    if (g_app == nullptr) return;
    KillTimer(g_app->hwnd_main, TIMER_VIDEO);
    g_app->video_seek_dragging = false;
    film_music().close();
    drop_video_subtitles();
    castlemist::vid::close();
}

void stop_video() {
    if (g_app == nullptr) {
        return;
    }
    KillTimer(g_app->hwnd_main, TIMER_VIDEO);
    g_app->video_seek_dragging = false;
    film_music().close();
    // Close the player before freeing the movie bytes: Bink reads from that
    // buffer until vid::close() returns (see video_player.h).
    castlemist::vid::close();
    g_app->cinp_video_bytes.clear();
    g_app->cinp_video_bytes.shrink_to_fit();
    g_app->cinp_video_sel = -1;
    drop_video_subtitles();
}

// Fills the audio-track combo ("All tracks" + one row per track). Only ever
// visible for a movie with more than one track.
void populate_video_tracks() {
    HWND cb = g_app->hwnd_video_track;
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    uint32_t n = castlemist::vid::track_count();
    if (n <= 1) {
        return;
    }
    // Row 0 is the "hear everything" debug option -- on a cinematic that really
    // means every dubbed language talking over each other, so it is not the
    // default; open() starts on the first voice track instead.
    SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"All tracks (all languages at once)"));
    for (uint32_t i = 0; i < n; ++i) {
        std::string lbl = castlemist::vid::track_label(i);
        std::wstring w(lbl.begin(), lbl.end());
        SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    int sel = castlemist::vid::active_track(); // -1 = mixed -> row 0
    SendMessageW(cb, CB_SETCURSEL, static_cast<WPARAM>(sel < 0 ? 0 : sel + 1), 0);
}

// Fills the CINP movie selector ("Movie 1/3 — fileId N").
void populate_video_clips() {
    HWND cb = g_app->hwnd_video_clip;
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    const auto& ids = g_app->current_entry().cinp_video_ids;
    for (size_t i = 0; i < ids.size(); ++i) {
        wchar_t it[80];
        swprintf(it, 80, L"Movie %zu/%zu — fileId %u", i + 1, ids.size(), ids[i]);
        SendMessageW(cb, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(it));
    }
    if (!ids.empty()) {
        SendMessageW(cb, CB_SETCURSEL, static_cast<WPARAM>(std::max(0, g_app->cinp_video_sel)), 0);
    }
}

void request_video_subtitles() {
    if (g_app == nullptr || !castlemist::vid::is_open()) return;
    using Search = VideoSubtitles::Search;
    const ExtractedEntry& e = g_app->current_entry();
    const std::string dat_path = g_app->data_gw2.file_info.file_path;
    const int clip = g_app->cinp_video_sel;
    std::function<castlemist::extract::MovieSubtitles(const LatestJobRunner::Token&)> find;

    if (e.kind == PreviewKind::Cinematic) {
        // The scene on show plays the movie: only its own lines are asked for.
        if (clip < 0 || clip >= static_cast<int>(e.cinp_video_ids.size())) return;
        const int sequence = clip < static_cast<int>(e.cinp_video_seq.size()) ? e.cinp_video_seq[clip] : -1;
        find = [dat_path, cinp = e.decompressed, file = e.cinp_video_ids[clip], sequence](const LatestJobRunner::Token&) {
            return castlemist::extract::scene_movie_subtitles(dat_path, cinp, {file}, sequence);
        };
    } else if (g_app->current_mft_index >= g_app->data_gw2.mft_data_list.size()) {
        g_app->video_subs.decline(Search::LooseFile);
    } else if (!castlemist::db::usable_for_archive()) {
        g_app->video_subs.decline(Search::NoIndex);  // it lists the scenes
    } else {
        find = [dat_path, cinps = castlemist::db::query_base_ids("", "CINP", 0, false, false, 100000),
                files = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1)](const LatestJobRunner::Token& t) {
            return castlemist::extract::find_movie_subtitles(dat_path, cinps, files, [&t] { return t.superseded(); });
        };
    }
    if (find) {
        const uint64_t generation = g_app->video_subs.begin();
        subtitle_runner().submit(generation, [generation, hwnd = g_app->hwnd_main,
                                              find = std::move(find)](const LatestJobRunner::Token& token) {
            auto result = std::make_unique<VideoSubtitlesResult>();
            result->generation = generation;
            try {
                result->found = find(token);
            } catch (const std::exception&) {
                result->found.complete = false;
            }
            if (token.superseded()) return;
            if (PostMessageW(hwnd, WM_APP_VIDEO_SUBS_DONE, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
        });
    } else {
        subtitle_runner().cancel(g_app->video_subs.generation());
    }
    update_video_ui(false);
}

void on_video_subtitles_done(LPARAM lparam) {
    const std::unique_ptr<VideoSubtitlesResult> result(reinterpret_cast<VideoSubtitlesResult*>(lparam));
    if (g_app == nullptr || !result) return;
    const uint32_t scene = result->found.cinp;
    if (!g_app->video_subs.settle(result->generation, std::move(result->found))) return;
    update_video_ui(false);
    // A film opened by itself: the scene that has its lines has its music too.
    Gw2Dat& dat = g_app->data_gw2;
    if (!scene || g_app->current_entry().kind != PreviewKind::Video || scene - 1 >= dat.mft_data_list.size()) return;
    try {
        const MftData& e = dat.mft_data_list[scene - 1];
        open_film_music(castlemist::cmp::decode_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0),
                        get_by_file_id(dat, g_app->current_mft_index + 1), -1);
    } catch (const std::exception&) {   // it plays without
    }
}

// Opens the entry's Bink stream in place and shows its first frame (paused).
// Returns an empty string on success, or a human-readable reason on failure.
std::wstring start_video(const ExtractedEntry& e) {
    if (!castlemist::vid::open(e.decompressed.data(), e.decompressed.size())) {
        std::string err = castlemist::vid::last_error();
        std::wstring w(err.begin(), err.end());
        return w.empty() ? L"the Bink runtime could not open this stream" : w;
    }
    const castlemist::vid::Info& vi = castlemist::vid::info();
    castlemist::gfx::begin_video(vi.width, vi.height);
    populate_video_tracks();
    present_video_frame();
    update_video_ui(true);
    request_video_subtitles();
    // ~120 Hz poll. pump() is a cheap BinkWait check until a frame is actually
    // due, so this costs almost nothing between frames and keeps A/V sync tight.
    SetTimer(g_app->hwnd_main, TIMER_VIDEO, 8, nullptr);
    return {};
}

// What a CINP ties together, for the text surface / info panel.
std::wstring cinematic_info_text(const ExtractedEntry& e, const std::wstring& error) {
    wchar_t b[400];
    swprintf(b, 400, L"Cinematic (CINP / CSCN v%d scene script)\r\n"
                     L"────────────────────────────────\r\n"
                     L"Sequences    %u\r\nMovies       %zu\r\nOther assets %zu\r\n"
                     L"Dialogue     %u slot(s), %zu with timed text\r\n",
             e.cinp_version, e.cinp_sequences, e.cinp_video_ids.size(), e.cinp_other_ids.size(),
             e.cinp_text_resources, e.subtitles.size());
    std::wstring s = b;
    for (size_t i = 0; i < e.cinp_video_ids.size(); ++i) {
        swprintf(b, 256, L"  movie %zu: fileId %u\r\n", i + 1, e.cinp_video_ids[i]);
        s += b;
    }
    for (uint32_t fid : e.cinp_other_ids) {
        swprintf(b, 256, L"  asset  : fileId %u\r\n", fid);
        s += b;
    }
    s += e.cinp_track_summary; // keeps the indented lists under the counts they expand
    if (e.cinp_video_ids.empty()) {
        s += L"\r\nThis is an IN-ENGINE cinematic: it directs actors, cameras and\r\n"
             L"sound on a timeline rather than playing a pre-rendered movie, so\r\n"
             L"there is nothing to play back here.\r\n";
        if (e.cinp_text_resources > 0 && e.subtitles.empty()) {
            s += L"Its dialogue slots carry no inline text -- the lines live in the\r\n"
                 L"localized string packs, reached by a token this browser cannot\r\n"
                 L"resolve yet.\r\n";
        }
    } else if (!error.empty()) {
        s += L"\r\nPlayback unavailable: " + error + L"\r\n";
    }
    if (!e.subtitles.empty()) {
        s += L"\r\nSubtitles\r\n";
        for (const SubtitleLine& l : e.subtitles) {
            swprintf(b, 256, L"  %6.2fs  ", l.time);
            s += b + l.text + L"\r\n";
        }
    }
    return s;
}

// Loads the Nth movie a CINP references and starts it. Returns "" or a reason.
std::wstring start_cinp_video(int index) {
    const auto& ids = g_app->current_entry().cinp_video_ids;
    if (index < 0 || index >= static_cast<int>(ids.size())) return L"this cinematic references no movie";

    HCURSOR prev = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    wchar_t s[128];
    swprintf(s, 128, L"Loading movie fileId %u…", ids[index]);
    SetWindowTextW(g_app->hwnd_status_label, s);
    UpdateWindow(g_app->hwnd_status_label);

    stop_video_stream();
    std::string error;
    g_app->cinp_video_bytes = load_video_by_fileid(g_app->data_gw2.file_info.file_path,
                                                  ids[index], &error);
    SetCursor(prev);
    SetWindowTextW(g_app->hwnd_status_label, L"Ready");
    if (g_app->cinp_video_bytes.empty()) {
        return error.empty() ? L"the referenced movie could not be read from the archive"
                             : L"the referenced movie could not be read: " + utf8_to_wide(error);
    }

    g_app->cinp_video_sel = index;
    if (!castlemist::vid::open(g_app->cinp_video_bytes.data(), g_app->cinp_video_bytes.size())) {
        std::string err = castlemist::vid::last_error();
        return std::wstring(err.begin(), err.end());
    }
    const castlemist::vid::Info& vi = castlemist::vid::info();
    castlemist::gfx::begin_video(vi.width, vi.height);
    populate_video_tracks();
    present_video_frame();
    update_video_ui(true);
    request_video_subtitles();
    const std::vector<int>& sequences = g_app->current_entry().cinp_video_seq;
    open_film_music(g_app->current_entry().decompressed, {ids[index]}, index < static_cast<int>(sequences.size()) ? sequences[index] : -1);
    SetTimer(g_app->hwnd_main, TIMER_VIDEO, 8, nullptr);
    return {};
}

// Info text shown under/behind the video surface (and when playback is impossible).
std::wstring video_info_text(const VideoMeta& v, const std::wstring& error) {
    wchar_t buf[1200];
    std::wstring runtime = L"(not loaded)";
    if (castlemist::vid::runtime_available()) {
        const std::string& ver = castlemist::vid::runtime_version();
        std::wstring wver(ver.begin(), ver.end());
        runtime = castlemist::vid::runtime_path();
        if (!wver.empty()) {
            runtime += L"   [" + wver + L"]";
        }
    }
    swprintf(buf, 1200,
             L"Video — %hs\r\n"
             L"────────────────────────────────\r\n"
             L"Resolution   %u x %u\r\n"
             L"Frames       %u\r\n"
             L"Frame rate   %.3f fps  (%u/%u)\r\n"
             L"Duration     %.2f s   (%ls)\r\n"
             L"Audio tracks %u\r\n"
             L"Alpha plane  %ls\r\n"
             L"────────────────────────────────\r\n"
             L"Runtime      %ls\r\n%ls",
             v.codec.c_str(), v.width, v.height, v.frames,
             v.fps_den ? static_cast<double>(v.fps_num) / v.fps_den : 0.0, v.fps_num, v.fps_den,
             v.seconds, castlemist::core::format_mmss(v.seconds).c_str(), v.tracks, v.has_alpha ? L"yes" : L"no",
             runtime.c_str(),
             error.empty() ? L"" : (L"\r\nPlayback unavailable: " + error + L"\r\n").c_str());
    std::wstring out = buf;
    // Per-track detail, once the stream is open and the tracks were probed.
    for (uint32_t i = 0; i < castlemist::vid::track_count(); ++i) {
        std::string lbl = castlemist::vid::track_label(i);
        out += L"  " + std::wstring(lbl.begin(), lbl.end()) + L"\r\n";
    }
    if (castlemist::vid::track_count() > 1) {
        out += L"\r\nThis movie carries one voice track per dubbed language "
               L"(the game plays track id 0 + language+1).\r\n";
    }
    return out;
}

// Render the clicked cntc sub-asset into the right-pane surfaces (texture / model /
// audio info / text), reusing the existing image/model/text controls.

} // namespace castlemist::ui
