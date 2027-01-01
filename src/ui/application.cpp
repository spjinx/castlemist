/// @file
/// @brief Application startup: window classes, the main window, and the message loop.
///
/// The startup order here is load-bearing:
///  1. The Common-Controls v6 activation context must be in force *before*
///     InitCommonControlsEx, or every control falls back to the Windows 95 look.
///  2. Direct3D initialisation happens per surface, from each surface's WM_CREATE.
///  3. The auto-loaders (struct template, string keys, index DB) run after the
///     window exists and immediately before the message loop -- never from
///     WM_CREATE, where a thrown exception aborts window creation and the
///     process exits silently after ~2 seconds with no window and no WER event.

#include "detail/app_state.h"
#include "detail/atlas_export.h"
#include "detail/background_open.h"
#include "detail/index_build.h"
#include "detail/setup_locations.h"
#include "detail/unity_export.h"
#include "detail/map_window.h"
#include "detail/map_window_live.h"
#include "detail/map_window_loader.h"

#include <ole2.h>

#include "castlemist/core/end_process.h"
#include "castlemist/core/env.h"
#include "castlemist/core/text.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/ui/application.h"
#include "castlemist/ui/shell_emote_play.h"
#include "castlemist/ui/shell_new_version.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cwchar>
#include <thread>

#include <map>

namespace castlemist::ui {

namespace {

/// @brief Where the GW2_* debug hooks write their dumps.
///
/// These paths used to be a hard-coded absolute directory on one developer's
/// machine, which meant every dump silently went nowhere for everybody else.
/// GW2_DUMP_DIR overrides; otherwise it is the user's temp directory, which
/// always exists and is always writable.
///
/// Returns a path with a trailing separator.
const std::string& dump_dir() {
    static const std::string dir = [] {
        if (const char* env = std::getenv("GW2_DUMP_DIR"); env != nullptr && *env != '\0') {
            std::string d = env;
            if (d.back() != '/' && d.back() != '\\') d.push_back('\\');
            return d;
        }
        char buf[MAX_PATH] = {0};
        DWORD n = GetTempPathA(MAX_PATH, buf);
        return n > 0 ? std::string(buf, n) : std::string(".\\");
    }();
    return dir;
}

/// @brief dump_dir() + @p name, for the one-off dump filenames below.
std::string dump_path(const char* name) { return dump_dir() + name; }

} // namespace

/// @brief `castlemist.exe [<Gw2.dat>] [<baseId>]`
///
/// Opening a 87 GB archive through a file dialog every time gets old quickly,
/// and a baseId on the command line means a link to an entry can be shared as
/// a command. Both arguments are optional and a bad one is ignored rather than
/// fatal: the window is already up, so the user can still open a dat by hand.
void apply_command_line(HWND hwnd, std::function<void()> then) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv == nullptr) {
        then();
        return;
    }

    const std::wstring dat = argc > 1 && GetFileAttributesW(argv[1]) != INVALID_FILE_ATTRIBUTES ? argv[1] : L"";
    // baseId is 1-based over the MFT, so the entry is base - 1 -- the ids in
    // docs/research/curated-test-ids.txt are baseIds.
    const unsigned long base = argc > 2 ? wcstoul(argv[2], nullptr, 10) : 0;
    LocalFree(argv);
    if (dat.empty()) {
        then();
        return;
    }
    start_load_dat(hwnd, dat, [base, then = std::move(then)](bool ok) {
        // The list is NOT told to select that row. Its rows are not MFT
        // indices -- entries without a baseId are skipped, so row 2870
        // is some other entry entirely -- and setting the selection
        // fires the list's own callback, which then races this one and
        // wins. Loading the entry directly is unambiguous; the list
        // simply stays where it is.
        if (ok && base > 0) on_entry_selected(static_cast<uint32_t>(base - 1));
        then();
    });
}

void prepare_process(HINSTANCE hInstance) {
    g_hinstance = hInstance;

    // Themed common controls and DPI awareness now come from the manifest
    // embedded by src/app/castlemist.rc.in, which applies before this runs.

    // Before any window class is registered: the class background brush is
    // taken from the palette, so the very first paint is already themed and
    // the window never flashes light before switching to dark.
    load_theme_preference();
    ensure_ui_fonts();
    // A Bink DLL picked in Tools > Set up castlemist (the game's own, used in place),
    // before anything asks the video player for its runtime.
    apply_saved_bink_dll();
    apply_setup_locations();

    INITCOMMONCONTROLSEX icc{sizeof(INITCOMMONCONTROLSEX),
                             ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_BAR_CLASSES |
                                 ICC_TREEVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    // The UI thread is an OLE STA: the shell's folder picker (Character Ripper >
    // Export pieces...) and drag-and-drop need it.
    OleInitialize(nullptr);

    castlemist::hex::register_class(hInstance);
    castlemist::ui::register_splitter_class(hInstance);
    castlemist::texpanel::register_class(hInstance);
    castlemist::structtree::register_class(hInstance);

    WNDCLASSEXW preview_class{};
    preview_class.cbSize = sizeof(preview_class);
    preview_class.style = CS_DBLCLKS;
    preview_class.lpfnWndProc = PreviewWndProc;
    preview_class.hInstance = hInstance;
    preview_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    preview_class.hbrBackground = nullptr;
    preview_class.lpszClassName = kPreviewClassName;
    RegisterClassExW(&preview_class);

    WNDCLASSEXW model_class{};
    model_class.cbSize = sizeof(model_class);
    model_class.style = CS_DBLCLKS;
    model_class.lpfnWndProc = ModelWndProc;
    model_class.hInstance = hInstance;
    model_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    model_class.hbrBackground = nullptr;
    model_class.lpszClassName = kModelClassName;
    RegisterClassExW(&model_class);

    // The "Game 1:1" surface, registered even when the build has no bgfx --
    // the window is simply never created in that case.
    WNDCLASSEXW bgfx_class{};
    bgfx_class.cbSize = sizeof(bgfx_class);
    bgfx_class.style = CS_DBLCLKS;
    bgfx_class.lpfnWndProc = BgfxWndProc;
    bgfx_class.hInstance = hInstance;
    bgfx_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    bgfx_class.hbrBackground = nullptr;
    bgfx_class.lpszClassName = kBgfxClassName;
    RegisterClassExW(&bgfx_class);

    // The icon is resource 1 in castlemist.exe (see src/app/resource.h).
    // LoadIconW picks the size Windows asks for out of the multi-size .ico, so
    // the title bar gets the 16px artwork and Alt-Tab the 32px one -- each
    // drawn for that size rather than scaled down from 256.
    HICON app_icon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    HICON app_icon_small = static_cast<HICON>(
        LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));

    WNDCLASSEXW main_class{};
    main_class.cbSize = sizeof(main_class);
    // No CS_HREDRAW / CS_VREDRAW: they repainted the whole client on every resize, and
    // layout_children already moves (and so repaints) whatever changed.
    main_class.style = 0;
    main_class.lpfnWndProc = MainWndProc;
    main_class.hInstance = hInstance;
    main_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    main_class.hIcon = app_icon;
    main_class.hIconSm = app_icon_small ? app_icon_small : app_icon;
    main_class.hbrBackground = theme_brush(kColBg);
    main_class.lpszClassName = kMainClassName;
    RegisterClassExW(&main_class);
}

int run(HINSTANCE hInstance, int cmd_show) {
    prepare_process(hInstance);

    // WS_CLIPCHILDREN: erasing the main window's background no longer fills over its
    // children. Without it every relayout, show/hide and resize filled the area under
    // the panes with the background brush, and the D3D previews showed that colour, or
    // a stretched old frame, until their next Present (UI2 audit F6).
    HWND hwnd = CreateWindowExW(0, kMainClassName, L"castlemist", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                                 CW_USEDEFAULT, 1500, 950, nullptr, build_menu(), hInstance, nullptr);
    if (hwnd == nullptr) {
        return 0;
    }

    ACCEL accel_entries[] = {{FVIRTKEY, VK_RETURN, static_cast<WORD>(ID_SEARCH_BUTTON)}};
    HACCEL accel_table = CreateAcceleratorTable(accel_entries, 1);

    sync_theme_menu();
    apply_titlebar_theme(hwnd);

    ShowWindow(hwnd, cmd_show);
    UpdateWindow(hwnd);
    refresh_theme(hwnd); // children exist by now; push the palette into them

    apply_command_line(hwnd, [] {});

    // How the GW2_*TEST hooks below that end the program leave: through WM_DESTROY and the
    // loop's own tail, so the sound, video and graphics objects are freed as on a normal
    // close (from upstream 52ac1a6 by Ridwan Hidayatullah).
    auto finish_test = [&](FILE* log_file) {
        if (log_file) std::fclose(log_file);
        DestroyWindow(hwnd);
        if (accel_table) DestroyAcceleratorTable(accel_table);
        return shutdown_tail(0);
    };

    // Debug: GW2_SCENE=<mftIndex> builds a synthetic coordinated scene (a grid of
    // that model at varied positions/rotations) to verify the map scene renderer.
    if (const char* sc = std::getenv("GW2_SCENE")) {
        try {
            load_dat_file(g_app->data_gw2,
                          "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
            on_archive_installed();  // R20 #9: the one binding transition
            g_app->dat_loaded = true;
            uint32_t idx = static_cast<uint32_t>(atoi(sc));
            ExtractedEntry e = extract_entry(g_app->data_gw2, idx);
            if (e.model) {
                std::vector<ModelPreview> models{*e.model};
                std::vector<castlemist::render::SceneInstance> insts;
                float step = e.model->radius * 2.6f;
                for (int gz = 0; gz < 3; ++gz)
                    for (int gx = 0; gx < 3; ++gx) {
                        castlemist::render::SceneInstance in;
                        in.model = 0;
                        in.pos[0] = (gx - 1) * step; in.pos[1] = 0; in.pos[2] = (gz - 1) * step;
                        in.rot[1] = (gx + gz) * 0.6f; // vary yaw per cell
                        in.scale = 1.0f;
                        insts.push_back(in);
                    }
                g_app->set_current_entry(std::move(e));
                castlemist::render::on_resize(1000, 800); // size the offscreen swapchain for the headless shot
                castlemist::render::set_scene(models, insts);
                castlemist::render::save_screenshot(dump_path("shot_scene.bmp").c_str());
                // GW2_SCENEGAME=1: also exercise the map GAME-shader path + inset
                // preview (the single-model extract carried gameMaterials).
                if (std::getenv("GW2_SCENEGAME")) {
                    castlemist::render::build_scene_game_materials(models);
                    castlemist::render::set_mode(castlemist::render::RenderMode::GameShader);
                    castlemist::render::save_screenshot(dump_path("shot_scene_game.bmp").c_str());
                    castlemist::render::set_scene_focus(0); // show the inset preview of model 0
                    castlemist::render::save_screenshot(dump_path("shot_scene_inset.bmp").c_str());
                }
            }
        } catch (const std::exception& ex) { MessageBoxA(hwnd, ex.what(), "scene failed", MB_OK); }
    }

    // Debug: GW2_AUDIOTEST=<mftIndex> exercises the audio detect+decode+play path
    // and logs the result (playback is best-effort in a headless environment).
    if (const char* at = std::getenv("GW2_AUDIOTEST")) {
        FILE* lf = std::fopen(dump_path("audiotest.txt").c_str(), "w");
        try {
            load_dat_file(g_app->data_gw2,
                          "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
            on_archive_installed();  // R20 #9: the one binding transition
            uint32_t idx = static_cast<uint32_t>(atoi(at));
            ExtractedEntry e = extract_entry(g_app->data_gw2, idx);
            bool isAudio = (e.kind == PreviewKind::Audio) && !e.audio_clips.empty();
            const std::vector<uint8_t> empty;
            const auto& ad = isAudio ? e.audio_clips.front().data : empty;
            castlemist::snd::ClipInfo info = isAudio ? castlemist::snd::probe(ad.data(), ad.size()) : castlemist::snd::ClipInfo{};
            bool played = isAudio && castlemist::snd::play(ad.data(), ad.size());
            if (lf) std::fprintf(lf, "index=%u kind=%d isAudio=%d clips=%zu codec=%s bytes=%zu probe.ok=%d %uHz %uch %.2fs play=%d\n",
                    idx, (int)e.kind, (int)isAudio, e.audio_clips.size(),
                    isAudio ? e.audio_clips.front().codec.c_str() : "", ad.size(),
                    (int)info.ok, info.sampleRate, info.channels, info.seconds, (int)played);
            if (played) {
                double dur = castlemist::snd::duration_seconds();
                Sleep(400); double p1 = castlemist::snd::position_seconds();
                bool sk = castlemist::snd::seek(dur * 0.5); double p2 = castlemist::snd::position_seconds();
                if (lf) std::fprintf(lf, "duration=%.2f pos@400ms=%.2f seek(50%%)=%d pos_after_seek=%.2f\n",
                                     dur, p1, (int)sk, p2);
                Sleep(400); castlemist::snd::stop();
            }
        } catch (const std::exception& ex) { if (lf) std::fprintf(lf, "exception: %s\n", ex.what()); }
        return finish_test(lf);
    }

    // Debug: GW2_PARSETEST=<baseId,baseId,...> extracts each entry and dumps its
    // detected kind + the head of its text preview -- validates the eula / ABIX /
    // txt* / CSCN summary parsers against the live dat.
    if (const char* pt = std::getenv("GW2_PARSETEST")) {
        FILE* lf = std::fopen(dump_path("parsetest.txt").c_str(), "w");
        try {
            load_dat_file(g_app->data_gw2,
                          "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
            on_archive_installed();  // R20 #9: the one binding transition
            std::string ids(pt);
            size_t start = 0;
            while (start < ids.size()) {
                size_t comma = ids.find(',', start);
                std::string tok = ids.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                start = (comma == std::string::npos) ? ids.size() : comma + 1;
                if (tok.empty()) continue;
                uint32_t base = (uint32_t)strtoul(tok.c_str(), nullptr, 10);
                if (base == 0) continue;
                try {
                    ExtractedEntry e = extract_entry(g_app->data_gw2, base - 1);
                    std::string head;
                    for (size_t i = 0; i < e.text_preview.size() && head.size() < 700; ++i) {
                        wchar_t c = e.text_preview[i];
                        head += (c >= 32 && c < 127) ? (char)c : (c == L'\n' ? '\n' : (c == L'\r' ? ' ' : '.'));
                    }
                    if (lf) {
                        std::fprintf(lf, "=== base %u : kind=%d ===\n", base, (int)e.kind);
                        if (e.is_image) {
                            unsigned long long sum = 0;
                            for (uint8_t px : e.preview_pixels) sum += px;
                            std::fprintf(lf, "image %ux%u pitch=%u  label=\"%s\"  pixelsum=%llu\n",
                                         e.preview_width, e.preview_height, e.preview_pitch,
                                         e.preview_format_label.c_str(), sum);
                        }
                        std::fprintf(lf, "%s\n\n", head.c_str());
                    }
                } catch (const std::exception& ex) {
                    if (lf) std::fprintf(lf, "=== base %u : EXCEPTION %s ===\n\n", base, ex.what());
                }
            }
        } catch (const std::exception& ex) { if (lf) std::fprintf(lf, "load exception: %s\n", ex.what()); }
        return finish_test(lf);
    }

    // Debug: GW2_VIDEOTEST=<baseId,baseId,...> extracts each entry, checks it is
    // detected as a Bink cinematic, opens it through dumps/binaries/bink2w64.dll,
    // decodes a run of frames, seeks, and dumps a BMP of the seeked frame.
    if (const char* vt = std::getenv("GW2_VIDEOTEST")) {
        FILE* lf = std::fopen(dump_path("videotest.txt").c_str(), "w");
        auto log = [&](const char* fmt, auto... a) { if (lf) { std::fprintf(lf, fmt, a...); std::fflush(lf); } };
        auto dump_bmp = [](const char* path, const uint8_t* bgra, int w, int h) {
            BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
            ih.biSize = sizeof(ih); ih.biWidth = w; ih.biHeight = -h; ih.biPlanes = 1;
            ih.biBitCount = 32; ih.biCompression = BI_RGB; ih.biSizeImage = w * h * 4;
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih);
            fh.bfSize = fh.bfOffBits + ih.biSizeImage;
            FILE* f = std::fopen(path, "wb");
            if (!f) return;
            std::fwrite(&fh, sizeof(fh), 1, f); std::fwrite(&ih, sizeof(ih), 1, f);
            std::fwrite(bgra, 1, (size_t)w * h * 4, f); std::fclose(f);
        };
        log("runtime_available=%d\n", (int)castlemist::vid::runtime_available());
        // The normal index auto-load runs after this hook returns, so open it here
        // -- the subtitle search needs the CINP list.
        {
            std::string ierr;
            bool iok = false;
            for (const std::wstring& cand : index_db_candidates())
                if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES &&
                    (iok = castlemist::db::open(cand, ierr)))
                    break;
            log("index db open=%d (%s)\n", (int)iok, ierr.c_str());
        }
        {
            const std::wstring& p = castlemist::vid::runtime_path();
            std::string ap(p.begin(), p.end());
            log("runtime_path=%s  version=%s  err=%s\n", ap.c_str(), castlemist::vid::runtime_version().c_str(),
                castlemist::vid::last_error().c_str());
        }
        try {
            load_dat_file(g_app->data_gw2,
                          "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
            on_archive_installed();  // R20 #9: the one binding transition
            std::string ids(vt);
            size_t start = 0;
            int which = 0;
            while (start < ids.size()) {
                size_t comma = ids.find(',', start);
                std::string tok = ids.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                start = (comma == std::string::npos) ? ids.size() : comma + 1;
                if (tok.empty()) continue;
                uint32_t base = (uint32_t)strtoul(tok.c_str(), nullptr, 10);
                if (base == 0) continue;
                try {
                    ExtractedEntry e = extract_entry(g_app->data_gw2, base - 1);
                    const VideoMeta& v = e.video;
                    log("=== base %u : kind=%d  decompressed=%zu bytes ===\n", base, (int)e.kind,
                        e.decompressed.size());
                    if (e.kind == PreviewKind::Cinematic) {
                        log("  CINEMATIC: %zu movie(s), %zu other asset(s), %zu subtitle lines\n",
                            e.cinp_video_ids.size(), e.cinp_other_ids.size(), e.subtitles.size());
                        for (uint32_t f : e.cinp_video_ids) log("    movie fileId %u\n", f);
                        for (uint32_t f : e.cinp_other_ids) log("    asset fileId %u\n", f);
                        for (const SubtitleLine& l : e.subtitles) {
                            std::string t(l.text.begin(), l.text.end());
                            log("    [seq %d] %7.2f - %7.2fs  %s\n", l.sequence, l.time, l.end_time,
                                t.c_str());
                        }
                        // Load + open the first movie exactly as the UI would.
                        if (!e.cinp_video_ids.empty()) {
                            std::string read_error;
                            std::vector<uint8_t> mv = load_video_by_fileid(
                                g_app->data_gw2.file_info.file_path, e.cinp_video_ids[0], &read_error);
                            log("    loaded movie 1: %zu bytes\n", mv.size());
                            if (!mv.empty() && castlemist::vid::open(mv.data(), mv.size())) {
                                log("    opened %ux%u %u frames, %u track(s)\n", castlemist::vid::info().width,
                                    castlemist::vid::info().height, castlemist::vid::info().frames, castlemist::vid::track_count());
                                for (uint32_t ti = 0; ti < castlemist::vid::track_count(); ++ti)
                                    log("      %s\n", castlemist::vid::track_label(ti).c_str());
                                castlemist::vid::close();
                            } else {
                                log("    open FAILED: %s\n",
                                    (read_error.empty() ? castlemist::vid::last_error() : read_error).c_str());
                            }
                        }
                        log("\n");
                        continue;
                    }
                    if (e.kind != PreviewKind::Video) { log("  NOT detected as video\n\n"); continue; }
                    log("  %s  %ux%u  %u frames  %u/%u fps  %.2fs  tracks=%u alpha=%d\n",
                        v.codec.c_str(), v.width, v.height, v.frames, v.fps_num, v.fps_den, v.seconds,
                        v.tracks, (int)v.has_alpha);
                    if (!castlemist::vid::open(e.decompressed.data(), e.decompressed.size())) {
                        log("  OPEN FAILED: %s\n\n", castlemist::vid::last_error().c_str());
                        continue;
                    }
                    log("  opened; has_audio=%d  tracks=%u\n", (int)castlemist::vid::has_audio(),
                        castlemist::vid::track_count());
                    for (uint32_t ti = 0; ti < castlemist::vid::track_count(); ++ti) {
                        const castlemist::vid::TrackInfo* tk = castlemist::vid::track(ti);
                        log("    %s  [type=0x%08X maxFrame=%u]\n", castlemist::vid::track_label(ti).c_str(),
                            tk ? tk->type : 0, tk ? tk->max_size : 0);
                    }
                    // Exercise track selection: mixed -> each track -> back to mixed.
                    for (int sel = -1; sel < (int)castlemist::vid::track_count(); ++sel) {
                        castlemist::vid::set_active_track(sel);
                        log("    set_active_track(%d) -> %d\n", sel, castlemist::vid::active_track());
                    }
                    castlemist::vid::set_active_track(-1);
                    // Subtitles: find the CINP that drives this movie and dump
                    // its timed dialogue. Needs the index DB for the CINP list.
                    if (castlemist::db::is_open()) {
                        std::vector<uint32_t> cinps =
                            castlemist::db::query_base_ids("", "CINP", 0, false, false, 100000);
                        std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, base - 1 + 1);
                        std::vector<SubtitleLine> subs;
                        uint32_t cinp = 0;
                        LARGE_INTEGER q0, q1, qf; QueryPerformanceFrequency(&qf);
                        QueryPerformanceCounter(&q0);
                        for (uint32_t fid : fids) {
                            cinp = find_video_subtitles(g_app->data_gw2.file_info.file_path, cinps, fid, subs);
                            if (cinp) break;
                        }
                        QueryPerformanceCounter(&q1);
                        log("  subtitle search: %zu CINP packs in %.2fs -> CINP %u, %zu lines\n",
                            cinps.size(), (double)(q1.QuadPart - q0.QuadPart) / qf.QuadPart, cinp, subs.size());
                        for (const SubtitleLine& l : subs) {
                            std::string t(l.text.begin(), l.text.end());
                            log("      %7.2fs  %s\n", l.time, t.c_str());
                        }
                    } else {
                        log("  subtitle search skipped: index DB not open\n");
                    }
                    int w = (int)castlemist::vid::info().width, h = (int)castlemist::vid::info().height;
                    // Decode a run of frames as the timer would, then seek.
                    castlemist::vid::play();
                    int decoded = 0;
                    LARGE_INTEGER fq, t0, t1; QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&t0);
                    while (decoded < 60) { if (castlemist::vid::pump()) ++decoded; else Sleep(1); }
                    QueryPerformanceCounter(&t1);
                    double wall = (double)(t1.QuadPart - t0.QuadPart) / fq.QuadPart;
                    log("  played %d frames in %.2fs (expected %.2fs), now at frame %u (%.2fs)\n",
                        decoded, wall, decoded * (double)castlemist::vid::info().fps_den / castlemist::vid::info().fps_num,
                        castlemist::vid::current_frame(), castlemist::vid::position_seconds());
                    castlemist::vid::pause();
                    uint32_t mid = castlemist::vid::info().frames / 2;
                    LARGE_INTEGER s0, s1; QueryPerformanceCounter(&s0);
                    castlemist::vid::seek_frame(mid);
                    QueryPerformanceCounter(&s1);
                    unsigned long long sum = 0;
                    const uint8_t* px = castlemist::vid::frame_bgra();
                    for (size_t k = 0; px && k < (size_t)w * h * 4; k += 4) sum += px[k] + px[k+1] + px[k+2];
                    log("  seek->%u took %.0f ms, frame=%u rgbsum=%llu\n", mid,
                        (double)(s1.QuadPart - s0.QuadPart) * 1000.0 / fq.QuadPart,
                        castlemist::vid::current_frame(), sum);
                    char path[256];
                    std::snprintf(path, sizeof(path),
                                  dump_path("videotest_%d_%u.bmp").c_str(), which, base);
                    if (px) dump_bmp(path, px, w, h);
                    log("  wrote %s\n\n", path);
                    castlemist::vid::close();
                    ++which;
                } catch (const std::exception& ex) {
                    log("=== base %u : EXCEPTION %s ===\n\n", base, ex.what());
                }
            }
        } catch (const std::exception& ex) { log("load exception: %s\n", ex.what()); }
        return finish_test(lf);   // WM_DESTROY shuts the video decoder down
    }

    // Debug: GW2_PIMGTEST=<mftIndex> composites a PIMG atlas and writes the RGBA
    // preview to a BMP for visual verification.
    if (const char* pt = std::getenv("GW2_PIMGTEST")) {
        FILE* lf = std::fopen(dump_path("pimgtest.txt").c_str(), "w");
        try {
            load_dat_file(g_app->data_gw2, "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
            on_archive_installed();  // R20 #9: the one binding transition
            uint32_t idx = static_cast<uint32_t>(atoi(pt));
            ExtractedEntry e = extract_entry(g_app->data_gw2, idx);
            if (lf) std::fprintf(lf, "index=%u kind=%d is_image=%d %ux%u fmt=%s pxbytes=%zu textlen=%zu\n",
                    idx, (int)e.kind, (int)e.is_image, e.preview_width, e.preview_height,
                    e.preview_format_label.c_str(), e.preview_pixels.size(), e.text_preview.size());
            if (!e.text_preview.empty()) {
                int len = WideCharToMultiByte(CP_UTF8, 0, e.text_preview.c_str(), -1, nullptr, 0, nullptr, nullptr);
                std::string u8(len > 0 ? len : 0, '\0');
                if (len > 0) WideCharToMultiByte(CP_UTF8, 0, e.text_preview.c_str(), -1, u8.data(), len, nullptr, nullptr);
                FILE* tf = std::fopen(dump_path("cntc_text.txt").c_str(), "w");
                if (tf) { std::fwrite(u8.data(), 1, u8.size(), tf); std::fclose(tf); }
            }
            // Content browser: verify a few referenced assets load into real sub-entries.
            if (e.kind == PreviewKind::Content && lf) {
                std::fprintf(lf, "content_asset_ids=%zu objects=%zu\n",
                             e.content_asset_ids.size(), e.content_objects.size());
                // Type histogram + codename samples: verifies the indexEntry-derived
                // contentType and the cntc string-table codename resolution.
                std::map<uint32_t, int> hist;
                for (const auto& o : e.content_objects) hist[o.type]++;
                int t = 0;
                for (const auto& kv : hist) {
                    const char* nm = content_type_name(kv.first);
                    std::fprintf(lf, "  type %-4u %-22s n=%d\n", kv.first, nm ? nm : "(unnamed)", kv.second);
                    if (++t >= 12) { std::fprintf(lf, "  ... %zu types total\n", hist.size()); break; }
                }
                int named = 0, labelled = 0;
                for (const auto& o : e.content_objects) {
                    if (!o.name.empty()) ++named;
                    if (!o.labels.empty()) ++labelled;
                }
                std::fprintf(lf, "  with slug id: %d / %zu   with readable labels: %d\n",
                             named, e.content_objects.size(), labelled);
                // Show objects that HAVE labels -- these are the ones the old
                // "first string = name" rule got wrong.
                int s = 0;
                for (const auto& o : e.content_objects) {
                    if (o.labels.empty()) continue;
                    const char* nm = content_type_name(o.type);
                    std::fprintf(lf, "  [%s] id=%-7u slug=%-13s labels=", nm ? nm : "?", o.id,
                                 o.name.empty() ? "-" : o.name.c_str());
                    for (size_t i = 0; i < o.labels.size() && i < 4; ++i)
                        std::fprintf(lf, "%s\"%s\"", i ? ", " : "", o.labels[i].c_str());
                    std::fprintf(lf, "\n");
                    if (++s >= 8) break;
                }
                int shown = 0;
                for (size_t i = 0; i < e.content_asset_ids.size() && shown < 8; i += 1 + e.content_asset_ids.size() / 8) {
                    uint32_t fid = e.content_asset_ids[i];
                    uint32_t base = get_by_base_id(g_app->data_gw2, fid);
                    if (!base) { std::fprintf(lf, "  fileId %u -> (not in dat)\n", fid); continue; }
                    try {
                        ExtractedEntry sub = extract_entry(g_app->data_gw2, base - 1);
                        std::fprintf(lf, "  fileId %u -> kind=%d is_image=%d %ux%u model=%d\n",
                                     fid, (int)sub.kind, (int)sub.is_image, sub.preview_width, sub.preview_height,
                                     (int)(sub.model != nullptr));
                        ++shown;
                    } catch (...) { std::fprintf(lf, "  fileId %u -> (extract failed)\n", fid); }
                }
            }
            if (e.is_image && !e.preview_pixels.empty()) {
                int w = (int)e.preview_width, h = (int)e.preview_height;
                int rowB = w * 3, pad = (4 - (rowB & 3)) & 3, stride = rowB + pad;
                uint32_t dataSize = stride * h, fileSize = 54 + dataSize;
                std::vector<uint8_t> bmp(fileSize, 0);
                uint8_t hdr[54] = {'B','M'};
                std::memcpy(hdr + 2, &fileSize, 4); uint32_t off = 54; std::memcpy(hdr + 10, &off, 4);
                uint32_t ih = 40; std::memcpy(hdr + 14, &ih, 4); std::memcpy(hdr + 18, &w, 4); std::memcpy(hdr + 22, &h, 4);
                uint16_t planes = 1, bpp = 24; std::memcpy(hdr + 26, &planes, 2); std::memcpy(hdr + 28, &bpp, 2);
                std::memcpy(bmp.data(), hdr, 54);
                for (int y = 0; y < h; ++y) {
                    const uint8_t* row = e.preview_pixels.data() + (size_t)(h - 1 - y) * w * 4;
                    uint8_t* d = bmp.data() + 54 + (size_t)y * stride;
                    for (int x = 0; x < w; ++x) { d[x*3+0] = row[x*4+2]; d[x*3+1] = row[x*4+1]; d[x*3+2] = row[x*4+0]; }
                }
                FILE* f = std::fopen(dump_path("pimg_preview.bmp").c_str(), "wb");
                if (f) { std::fwrite(bmp.data(), 1, bmp.size(), f); std::fclose(f); }
            }
        } catch (const std::exception& ex) { if (lf) std::fprintf(lf, "exception: %s\n", ex.what()); }
        return finish_test(lf);
    }


    // Debug: GW2_AUTOLOAD=<mftIndex> loads a Gw2.dat and applies that entry
    // synchronously (drives the real model pipeline for headless skinning checks).
    // GW2_DAT overrides which .dat -- same reasoning as GW2_DUMP_DIR above: the
    // Steam path below is only one of several places GW2 gets installed.
    if (const char* al = std::getenv("GW2_AUTOLOAD")) {
        try {
            const char* dat_env = std::getenv("GW2_DAT");
            load_dat_file(g_app->data_gw2,
                          dat_env && *dat_env
                              ? dat_env
                              : "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
            on_archive_installed();  // R20 #9: the one binding transition
            g_app->dat_loaded = true;
            uint32_t idx = static_cast<uint32_t>(atoi(al));
            ExtractedEntry e = extract_entry(g_app->data_gw2, idx);
            bool isMap = (e.kind == PreviewKind::Map);
            if (isMap) {   // as the extract thread does for a clicked map entry
                const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, idx + 1);
                e.text_preview = map_preview_text(g_app->data_gw2.file_info.file_path, fids.empty() ? 0 : fids.front());
            }
            apply_extracted_entry(idx, std::move(e));
            castlemist::render::on_resize(1000, 800);
            if (const char* li = std::getenv("GW2_LIGHTINT")) castlemist::render::set_light_intensity((float)atof(li));
            // Debug: GW2_ORBIT="yaw,pitch" (radians) + GW2_ZOOM=factor to frame a
            // specific detail headlessly (e.g. view the roof caps from below).
            if (const char* ob = std::getenv("GW2_ORBIT")) {
                float y = 0, p = 0; sscanf(ob, "%f,%f", &y, &p); castlemist::render::orbit(y, p);
            }
            if (const char* zm = std::getenv("GW2_ZOOM")) {
                float z = (float)atof(zm); if (z > 0.01f) castlemist::render::zoom(z);
            }
            if (isMap) {
                // A map entry previews as text (world_summary); the Map Window
                // (GW2_MAPWIN) is the map's headless shot.
            } else {
                castlemist::render::set_show_skeleton(false); // isolate the MESH
                castlemist::render::set_animation(-1);
                castlemist::render::save_screenshot(dump_path("shot_bind.bmp").c_str());
                // Debug: GW2_COLORBY=1 shoots the colour-by debug view in Shader mode with
                // the shaders' Time pinned to 0 s: two ordinary shots first
                // (shot_colorby_shading_a/b.bmp, which must match each other), one per mode
                // (shot_colorby_submesh/material/island/worldnormal.bmp), the island mode with the LOD
                // row (shot_colorby_row_island.bmp), then off again (shot_colorby_off.bmp,
                // which must match shot_colorby_shading_a.bmp byte for byte). Each mode's
                // legend, as the shell asks for it (kColorByLegendRows), alone and with the
                // LOD row, goes to colorby.txt. Before shot_shader.bmp, which scripts wait for.
                if (std::getenv("GW2_COLORBY")) {
                    namespace r = castlemist::render;
                    r::set_mode(r::RenderMode::GameShader);
                    r::set_time_pin(0.0f);
                    r::save_screenshot(dump_path("shot_colorby_shading_a.bmp").c_str());
                    r::save_screenshot(dump_path("shot_colorby_shading_b.bmp").c_str());
                    FILE* lg = std::fopen(dump_path("colorby.txt").c_str(), "w");
                    const struct {
                        r::ColorBy by;
                        const char* name;
                    } modes[] = {{r::ColorBy::Submesh, "submesh"}, {r::ColorBy::Material, "material"},
                                 {r::ColorBy::UvIsland, "island"}, {r::ColorBy::WorldNormal, "worldnormal"}};
                    auto legend = [&](const char* name, const char* where) {
                        if (!lg) return;
                        const std::vector<r::ColorByRow> rows = r::color_by_legend(r::kColorByLegendRows);
                        std::fprintf(lg, "== %s, %s (%zu rows)\n", name, where, rows.size());
                        for (const r::ColorByRow& row : rows) {
                            if (row.swatch)
                                std::fprintf(lg, "%5u #%02x%02x%02x %s\n", row.index, row.r, row.g, row.b, row.name.c_str());
                            else
                                std::fprintf(lg, "              %s\n", row.name.c_str());
                        }
                    };
                    for (const auto& m : modes) {
                        r::set_color_by(m.by);
                        r::save_screenshot(dump_path((std::string("shot_colorby_") + m.name + ".bmp").c_str()).c_str());
                        legend(m.name, "shown level");
                        r::set_lod_side_by_side(true);
                        if (m.by == r::ColorBy::UvIsland)
                            r::save_screenshot(dump_path("shot_colorby_row_island.bmp").c_str());
                        legend(m.name, "LOD row");
                        r::set_lod_side_by_side(false);
                    }
                    r::set_color_by(r::ColorBy::Off);
                    r::save_screenshot(dump_path("shot_colorby_off.bmp").c_str());
                    if (lg) std::fclose(lg);
                    r::set_time_pin(-1.0f);
                    r::set_mode(g_app->model_mode);
                }
                // Debug: GW2_GAMESHOT=1 also draws the entry on the "Game 1:1" bgfx
                // surface (same GW2_ORBIT) and writes shot_game11.bmp.
                if (std::getenv("GW2_GAMESHOT") && g_app->hwnd_model_bgfx &&
                    castlemist::gw2bgfxview::initialize(g_app->hwnd_model_bgfx)) {
                    castlemist::gw2bgfxview::on_resize(1000, 800);
                    std::string gerr;
                    if (castlemist::gw2bgfxview::set_model(g_app->data_gw2, idx, gerr)) {
                        if (const char* ob = std::getenv("GW2_ORBIT")) {
                            float y = 0, p = 0; sscanf(ob, "%f,%f", &y, &p); castlemist::gw2bgfxview::orbit(y, p);
                        }
                        if (const char* zm = std::getenv("GW2_ZOOM")) castlemist::gw2bgfxview::zoom((float)atof(zm));
                        castlemist::gw2bgfxview::save_screenshot(dump_path("shot_game11.bmp").c_str());
                    }
                    std::fprintf(stderr, "GAMESHOT: %s\n", castlemist::gw2bgfxview::last_status().c_str());
                }
                // Debug: GW2_CONTENTSHOT=<n> on a cntc entry: presses the toolbar's "Game 1:1",
                // then loads the first <n> referenced assets that are models, each as a click on
                // its asset row does (load_content_asset_fid), lets the surface repaint if that
                // asked it to, and writes shot_content_<i>_<fileId>_game11.bmp. One stderr line
                // each says whether the surface holds a model. GW2_GAMESHOT loads the row itself
                // and so does not show which row the view picks for a content preview.
                if (const char* cs = std::getenv("GW2_CONTENTSHOT");
                    cs && g_app->current_entry().kind == PreviewKind::Content && castlemist::gw2bgfxview::available() &&
                    g_app->hwnd_model_bgfx && g_app->hwnd_mode_gw2bgfx) {
                    namespace gv = castlemist::gw2bgfxview;
                    auto press = [](bool on) {
                        SendMessageW(g_app->hwnd_mode_gw2bgfx, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
                        SendMessageW(g_app->hwnd_main, WM_COMMAND, MAKEWPARAM(ID_MODE_GW2BGFX, BN_CLICKED),
                                     reinterpret_cast<LPARAM>(g_app->hwnd_mode_gw2bgfx));
                    };
                    press(true);
                    std::fprintf(stderr, "CONTENTSHOT: Game 1:1 on, no asset picked: model %d (%s)\n",
                                 gv::has_model() ? 1 : 0, gv::last_status().c_str());
                    const int want = std::max(1, std::atoi(cs));
                    int shot = 0;
                    std::vector<uint32_t> seen;
                    for (const auto& o : g_app->current_entry().content_objects) {
                        for (uint32_t fid : o.assets) {
                            if (shot >= want) break;
                            if (std::find(seen.begin(), seen.end(), fid) != seen.end()) continue;
                            seen.push_back(fid);
                            load_content_asset_fid(fid);
                            if (!g_app->content_sub_loaded || g_app->content_sub.kind != PreviewKind::Model) continue;
                            const bool visible = IsWindowVisible(g_app->hwnd_model_bgfx) != FALSE;
                            UpdateWindow(g_app->hwnd_model_bgfx);   // the pending WM_PAINT, if there is one
                            gv::on_resize(1000, 800);
                            const std::string name = "shot_content_" + std::to_string(shot) + "_" +
                                                     std::to_string(fid) + "_game11.bmp";
                            const bool has = gv::has_model();
                            const bool saved = gv::save_screenshot(dump_path(name.c_str()).c_str());
                            std::fprintf(stderr, "CONTENTSHOT %d: asset fileId %u: visible %d, model %d, shot %d (%s)\n",
                                         shot, fid, visible ? 1 : 0, has ? 1 : 0, saved ? 1 : 0,
                                         gv::last_status().c_str());
                            ++shot;
                        }
                        if (shot >= want) break;
                    }
                    if (shot == 0) std::fprintf(stderr, "CONTENTSHOT: no referenced asset is a model\n");
                    press(false);
                    castlemist::render::on_resize(1000, 800);   // the toggle relaid the window out
                }
                // Debug: GW2_GIZMOTEST exercises the Blender-style gizmo headlessly --
                // draws each mode, applies a programmatic transform, and checks that
                // hit-testing an axis tip returns that axis.
                if (std::getenv("GW2_GIZMOTEST")) {
                    const std::string base = dump_dir();
                    castlemist::render::set_show_grid(true);
                    castlemist::render::set_gizmo_mode(castlemist::render::GizmoMode::Translate);
                    castlemist::render::reset_object_transform();
                    castlemist::render::save_screenshot((base + "shot_gizmo_move.bmp").c_str());
                    float p[3] = {0.4f, 0.2f, 0.0f}, r[3] = {0, 35, 0}, s[3] = {1.2f, 1.0f, 0.8f};
                    castlemist::render::set_object_transform(p, r, s);
                    castlemist::render::save_screenshot((base + "shot_gizmo_xform.bmp").c_str());
                    castlemist::render::set_gizmo_mode(castlemist::render::GizmoMode::Rotate);
                    castlemist::render::save_screenshot((base + "shot_gizmo_rot.bmp").c_str());
                    castlemist::render::set_gizmo_mode(castlemist::render::GizmoMode::Scale);
                    castlemist::render::save_screenshot((base + "shot_gizmo_scale.bmp").c_str());
                    castlemist::render::reset_object_transform();
                    castlemist::render::set_gizmo_mode(castlemist::render::GizmoMode::Translate);
                    // Simulate a drag along +Y: begin near center, move up on screen.
                    int cx = 500, cy = 400;
                    int hit = castlemist::render::gizmo_pick(cx, cy);
                    bool grabbed = castlemist::render::gizmo_begin(cx, cy - 60);
                    if (grabbed) { castlemist::render::gizmo_update(cx, cy - 160); castlemist::render::gizmo_end(); }
                    float op[3], orr[3], os[3];
                    castlemist::render::get_object_transform(op, orr, os);
                    FILE* gf = std::fopen((base + "gizmotest.txt").c_str(), "w");
                    if (gf) {
                        std::fprintf(gf, "pick@center=%d grabbed=%d after-drag pos=(%.3f,%.3f,%.3f)\n", hit,
                                     grabbed ? 1 : 0, op[0], op[1], op[2]);
                        std::fclose(gf);
                    }
                    castlemist::render::save_screenshot((base + "shot_gizmo_drag.bmp").c_str());
                }
                // Debug: GW2_LODTEST dumps wireframe at LOD0 vs the highest LOD (to see
                // triangle reduction) + a reduced-texture shot, then restores.
                if (std::getenv("GW2_LODTEST")) {
                    int nsub = castlemist::render::submesh_count(), maxlod = castlemist::render::max_lod_count();
                    std::printf("LODTEST: submeshes=%d maxLODs=%d\n", nsub, maxlod);
                    castlemist::render::set_mode(castlemist::render::RenderMode::Wireframe);
                    castlemist::render::set_submesh_lod(-1, 0);
                    castlemist::render::save_screenshot(dump_path("shot_lod0.bmp").c_str());
                    castlemist::render::set_submesh_lod(-1, maxlod - 1);
                    castlemist::render::save_screenshot(dump_path("shot_lodmax.bmp").c_str());
                    castlemist::render::set_submesh_lod(-1, 0);
                    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
                    castlemist::render::set_submesh_tex_reduced(-1, true);
                    castlemist::render::save_screenshot(dump_path("shot_texreduced.bmp").c_str());
                    castlemist::render::set_submesh_tex_reduced(-1, false);
                }
                // Debug: GW2_MATTEST=<donor model fileId> drives the Materials window
                // headlessly: a live uniform edit, then the first material redrawn
                // with the donor's first material (shot_mat_*.bmp, mattest.txt).
                if (const char* mt = std::getenv("GW2_MATTEST"))
                    run_material_selftest(dump_dir(), static_cast<uint32_t>(std::strtoul(mt, nullptr, 10)));
                // Baked particle/light effects test: warm the sim over real time
                // (each save_screenshot renders one frame with wall-clock dt), then
                // capture two frames to prove the effects animate on an idle model.
                if (std::getenv("GW2_FXTEST")) {
                    const std::string base = dump_dir();
                    FILE* lg = fopen(dump_path("fxtest.txt").c_str(), "w");
                    int c=0,e=0,l=0,live=0;
                    castlemist::render::effect_stats(c,e,l,live);
                    if (lg) fprintf(lg, "clouds=%d emitters=%d lights=%d\n", c,e,l);
                    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
                    for (int i = 0; i < 50; ++i) { castlemist::render::render(); Sleep(20); }
                    castlemist::render::effect_stats(c,e,l,live);
                    if (lg) fprintf(lg, "after warmup: live=%d\n", live);
                    castlemist::render::save_screenshot((std::string(base)+"shot_fx_a.bmp").c_str());
                    for (int i = 0; i < 20; ++i) { castlemist::render::render(); Sleep(20); }
                    castlemist::render::effect_stats(c,e,l,live);
                    if (lg) fprintf(lg, "frame B: live=%d\n", live);
                    castlemist::render::save_screenshot((std::string(base)+"shot_fx_b.bmp").c_str());
                    // Also in Shader mode (real game materials on the particles).
                    castlemist::render::set_mode(castlemist::render::RenderMode::GameShader);
                    for (int i = 0; i < 20; ++i) { castlemist::render::render(); Sleep(20); }
                    castlemist::render::save_screenshot((std::string(base)+"shot_fx_shader.bmp").c_str());
                    if (lg) fclose(lg);
                }
                // Live cloth simulation test: capture the rest mesh, enable cloth,
                // warm the solver over real frames, then capture the draped mesh +
                // log displacement stats. PROOF it works: cloth_enabled() true (the
                // sim built), locked>0 (top band pinned), maxDisp grows > 0 while the
                // draped BMP differs from the rest BMP.
                if (std::getenv("GW2_CLOTHTEST")) {
                    const std::string base = dump_dir();
                    FILE* lg = fopen(dump_path("clothtest.txt").c_str(), "w");
                    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
                    castlemist::render::render();
                    castlemist::render::save_screenshot((base + "shot_cloth_rest.bmp").c_str());
                    if (lg) fprintf(lg, "has_cloth=%d\n", castlemist::render::has_cloth() ? 1 : 0);
                    castlemist::render::set_cloth_enabled(true);
                    if (lg) fprintf(lg, "cloth_enabled=%d\n", castlemist::render::cloth_enabled() ? 1 : 0);
                    int v = 0, lk = 0; float mx = 0, mn = 0;
                    for (int i = 0; i < 120; ++i) { castlemist::render::render(); Sleep(16); }  // ~2 s of draping
                    castlemist::render::cloth_stats(v, lk, mx, mn);
                    if (lg) fprintf(lg, "verts=%d locked=%d maxDisp=%.3f meanDisp=%.3f\n", v, lk, mx, mn);
                    castlemist::render::save_screenshot((base + "shot_cloth_draped.bmp").c_str());
                    // Wind test: blow +X and let it settle, prove the sheet reacts.
                    castlemist::render::set_cloth_wind(600.0f, 0.0f, 0.0f);
                    for (int i = 0; i < 90; ++i) { castlemist::render::render(); Sleep(16); }
                    castlemist::render::cloth_stats(v, lk, mx, mn);
                    if (lg) fprintf(lg, "after wind: maxDisp=%.3f meanDisp=%.3f\n", mx, mn);
                    castlemist::render::save_screenshot((base + "shot_cloth_wind.bmp").c_str());
                    castlemist::render::set_cloth_wind(0, 0, 0);
                    castlemist::render::set_cloth_enabled(false);
                    if (lg) fclose(lg);
                }
                // Real game (bgfx DXBC) shaders: bind pose first.
                castlemist::render::set_mode(castlemist::render::RenderMode::GameShader);
                castlemist::render::save_screenshot(dump_path("shot_shader.bmp").c_str());
                // Debug: GW2_CLIPSHOT="<clip name>:<t>,<t>,..." selects that clip in both views and
                // writes shot_clip_<name>_<t>_shader.bmp (Shader mode), _full.bmp and, with GW2_GAMESHOT,
                // shot_clip_<name>_<t>_game11.bmp at each time in seconds: clip-driven material
                // state (clip_material_anim.h) checked headlessly. "rest" as the time is no clip.
                // With GW2_GAMESHOT it then checks the surface switch (R36): the clip and time
                // are set on the Shader view only, the "Game 1:1" button is pressed through its
                // own WM_COMMAND (which reloads that view), and shot_clip_<name>_<t>_switch_game11.bmp
                // must match the direct shot. stderr gets what each view and the toolbar show.
                if (const char* cs = std::getenv("GW2_CLIPSHOT")) {
                    const std::string spec = cs;
                    const size_t colon = spec.find(':');
                    const std::string name = spec.substr(0, colon);
                    int clip = -1;
                    for (int ci = 0; ci < castlemist::render::animation_count(); ++ci)
                        if (name == castlemist::render::animation_name(ci)) { clip = ci; break; }
                    std::fprintf(stderr, "CLIPSHOT: clip '%s' = %d\n", name.c_str(), clip);
                    const bool game11 = std::getenv("GW2_GAMESHOT") && castlemist::gw2bgfxview::has_model();
                    std::vector<std::string> toks;
                    for (size_t at = colon == std::string::npos ? spec.size() : colon + 1; at < spec.size();) {
                        const size_t end = std::min(spec.find(',', at), spec.size());
                        toks.push_back(spec.substr(at, end - at));
                        at = end + 1;
                    }
                    for (const std::string& tok : toks) {
                        const bool rest = tok == "rest";
                        if (!rest && clip < 0) continue;
                        const float t = rest ? 0.0f : static_cast<float>(std::atof(tok.c_str()));
                        castlemist::render::set_animation(rest ? -1 : clip);
                        castlemist::render::set_anim_time(t);
                        const std::string stem = "shot_clip_" + name + "_" + tok;
                        castlemist::render::save_screenshot(dump_path((stem + "_shader.bmp").c_str()).c_str());
                        castlemist::render::set_mode(castlemist::render::RenderMode::Full);
                        castlemist::render::save_screenshot(dump_path((stem + "_full.bmp").c_str()).c_str());
                        castlemist::render::set_mode(castlemist::render::RenderMode::GameShader);
                        if (game11) {
                            castlemist::gw2bgfxview::set_animation(rest ? -1 : clip);
                            castlemist::gw2bgfxview::set_anim_time(t);
                            castlemist::gw2bgfxview::save_screenshot(dump_path((stem + "_game11.bmp").c_str()).c_str());
                        }
                    }
                    if (game11 && clip >= 0 && g_app->hwnd_mode_gw2bgfx != nullptr) {
                        auto press = [](bool on) {   // the toolbar's "Game 1:1" toggle, as a click
                            SendMessageW(g_app->hwnd_mode_gw2bgfx, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
                            SendMessageW(g_app->hwnd_main, WM_COMMAND, MAKEWPARAM(ID_MODE_GW2BGFX, BN_CLICKED),
                                         reinterpret_cast<LPARAM>(g_app->hwnd_mode_gw2bgfx));
                        };
                        auto toolbar = [] {
                            wchar_t w[64] = L"";
                            if (g_app->hwnd_anim_time) GetWindowTextW(g_app->hwnd_anim_time, w, 64);
                            const int pos = g_app->hwnd_anim_seek
                                                ? static_cast<int>(SendMessageW(g_app->hwnd_anim_seek, TBM_GETPOS, 0, 0))
                                                : -1;
                            return std::to_string(pos) + " \"" + wide_to_utf8(w) + "\"";
                        };
                        for (const std::string& tok : toks) {
                            if (tok == "rest") continue;
                            const float t = static_cast<float>(std::atof(tok.c_str()));
                            castlemist::gw2bgfxview::set_animation(-1);   // as a stale view would be
                            castlemist::render::set_animation(clip);
                            castlemist::render::set_anim_time(t);
                            castlemist::render::set_playing(false);
                            press(true);
                            castlemist::gw2bgfxview::on_resize(1000, 800);   // the direct shots' size
                            const std::string stem = "shot_clip_" + name + "_" + tok;
                            castlemist::gw2bgfxview::save_screenshot(
                                dump_path((stem + "_switch_game11.bmp").c_str()).c_str());
                            std::fprintf(stderr, "CLIPSHOT switch %s: game11 clip=%d '%s' t=%.3f playing=%d toolbar=%s\n",
                                         tok.c_str(), castlemist::gw2bgfxview::current_animation(),
                                         castlemist::gw2bgfxview::animation_name(castlemist::gw2bgfxview::current_animation()),
                                         castlemist::gw2bgfxview::anim_time(),
                                         castlemist::gw2bgfxview::is_playing() ? 1 : 0, toolbar().c_str());
                            castlemist::gw2bgfxview::set_anim_time(t + 0.125f);   // moved while shown
                            press(false);
                            std::fprintf(stderr, "CLIPSHOT switch back %s: shader clip=%d t=%.3f toolbar=%s\n",
                                         tok.c_str(), castlemist::render::current_animation(),
                                         castlemist::render::anim_time(), toolbar().c_str());
                        }
                        // Playing carries over too.
                        castlemist::render::set_animation(clip);
                        castlemist::render::set_playing(true);
                        press(true);
                        std::fprintf(stderr, "CLIPSHOT switch playing: game11 clip=%d playing=%d\n",
                                     castlemist::gw2bgfxview::current_animation(),
                                     castlemist::gw2bgfxview::is_playing() ? 1 : 0);
                        press(false);
                        std::fprintf(stderr, "CLIPSHOT switch back playing: shader playing=%d\n",
                                     castlemist::render::is_playing() ? 1 : 0);
                        castlemist::render::set_playing(false);
                        castlemist::gw2bgfxview::set_playing(false);
                        // The toggle relaid the window out and so resized both views: put back the
                        // hook's size for the shots that follow.
                        castlemist::gw2bgfxview::on_resize(1000, 800);
                        castlemist::render::on_resize(1000, 800);
                    }
                    castlemist::render::set_animation(-1);
                    if (game11) castlemist::gw2bgfxview::set_animation(-1);
                }
                // Debug: GW2_SCROLLTEST=<ms> writes shot_shader_later.bmp that long after
                // shot_shader.bmp: a material scrolling its UVs (texTransforms) differs.
                if (const char* st = std::getenv("GW2_SCROLLTEST")) {
                    Sleep(static_cast<DWORD>(std::max(1, std::atoi(st))));
                    castlemist::render::save_screenshot(dump_path("shot_shader_later.bmp").c_str());
                }
                // Debug: GW2_DYES="id/material,..." (up to four channels; material
                // 0 cloth .. 3 fur) re-dyes armor or a mount in place, as the Dyes window does,
                // and writes shot_dyed{,_shader,_game11}.bmp.
                if (const char* dy = std::getenv("GW2_DYES")) {
                    content_map_usable();
                    std::string spec = dy;
                    size_t ch = 0, at = 0;
                    while (ch < 4 && at <= spec.size()) {
                        const size_t end = std::min(spec.find(',', at), spec.size());
                        unsigned id = 0, mat = 0;
                        if (std::sscanf(spec.substr(at, end - at).c_str(), "%u/%u", &id, &mat) >= 1)
                            current_dyes()[ch] = {id, static_cast<int>(mat)};
                        ++ch;
                        at = end + 1;
                    }
                    std::fprintf(stderr, "DYES: rebake=%d\n", rebake_armor_dyes() ? 1 : 0);
                    castlemist::render::save_screenshot(dump_path("shot_dyed_shader.bmp").c_str());
                    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
                    castlemist::render::save_screenshot(dump_path("shot_dyed.bmp").c_str());
                    castlemist::render::set_mode(castlemist::render::RenderMode::GameShader);
                    if (std::getenv("GW2_GAMESHOT") && castlemist::gw2bgfxview::has_model())
                        castlemist::gw2bgfxview::save_screenshot(dump_path("shot_dyed_game11.bmp").c_str());
                }
                // Accurate Granny animation + original DXBC shaders together: play the
                // first real motion clip and capture two distinct frames in Shader mode.
                {
                    int motion = castlemist::render::first_motion_animation();
                    if (motion >= 0) {
                        float du = castlemist::render::animation_duration(motion);
                        castlemist::render::set_animation(motion);
                        castlemist::render::set_anim_time(du * 0.30f);
                        castlemist::render::save_screenshot(dump_path("shot_shader_anim1.bmp").c_str());
                        castlemist::render::set_anim_time(du * 0.70f);
                        castlemist::render::save_screenshot(dump_path("shot_shader_anim2.bmp").c_str());
                    }
                }
                castlemist::render::set_animation(-1);
                castlemist::render::set_mode(castlemist::render::RenderMode::Full);
                // Pose the longest real embedded clip (to check whether the sword
                // assembles into the hand vs the separated zeropose).
                {
                    int best = -1; float bestDur = 0.05f;
                    for (int ci = 0; ci < castlemist::render::animation_count(); ++ci) {
                        float du = castlemist::render::animation_duration(ci);
                        if (du > bestDur) { bestDur = du; best = ci; }
                    }
                    if (best >= 0) {
                        castlemist::render::set_animation(best);
                        castlemist::render::set_anim_time(bestDur * 0.5f);
                        castlemist::render::save_screenshot(dump_path("shot_clip.bmp").c_str());
                    }
                    castlemist::render::set_animation(-1);
                }
                // Debug: GW2_RELOADSEQ="<mft>[@<clip>:<t>],..." (or f<fileId>) loads each entry in turn, in one
                // process, as a list click does, and writes shot_seq_<i>_<mft>[_<clip>_<t>]_shader.bmp
                // and (with GW2_GAMESHOT) _game11.bmp: the same entry shot after different earlier
                // ones must come out the same, or something a load leaves behind decides what
                // the next one draws. The clip is looked up by name in each view. A step that
                // cannot be shot as asked (a malformed entry, a time that is not a finite number
                // >= 0, a clip a view does not have, a failed load or capture) writes no image for
                // that view and says why on stderr ("RELOADSEQ <i>: ..."), so no file is labelled
                // with a clip it does not show.
                if (const char* rs = std::getenv("GW2_RELOADSEQ")) {
                    const std::string spec = rs;
                    int step = 0;
                    for (size_t at = 0; at < spec.size(); ++step) {
                        const size_t end = std::min(spec.find(',', at), spec.size());
                        const std::string tok = spec.substr(at, end - at);
                        at = end + 1;
                        const size_t atSign = tok.find('@');
                        const std::string idText = tok.substr(0, atSign);
                        const bool byFileId = !idText.empty() && idText[0] == 'f';
                        // "f<fileId>" names the entry by file id (as the hall's 1018796 is known).
                        char* idEnd = nullptr;
                        const char* idDigits = idText.c_str() + (byFileId ? 1 : 0);
                        const unsigned long idNum = std::strtoul(idDigits, &idEnd, 10);
                        if (*idDigits < '0' || *idDigits > '9' || *idEnd != '\0' || idNum > UINT32_MAX) {
                            std::fprintf(stderr, "RELOADSEQ %d: '%s' is not <mft>[@<clip>:<t>] or f<fileId>[...]; skipped\n",
                                         step, tok.c_str());
                            continue;
                        }
                        uint32_t sIdx = static_cast<uint32_t>(idNum);
                        if (byFileId) {
                            const uint32_t base = get_by_base_id(g_app->data_gw2, sIdx);
                            if (base == 0) {
                                std::fprintf(stderr, "RELOADSEQ %d: no entry has fileId %u; skipped\n", step, sIdx);
                                continue;
                            }
                            sIdx = base - 1;
                        }
                        std::string clipName;
                        float clipT = 0.0f;
                        if (atSign != std::string::npos) {
                            const std::string c = tok.substr(atSign + 1);
                            const size_t colon = c.find(':');
                            clipName = c.substr(0, colon);
                            if (colon != std::string::npos) {
                                char* tEnd = nullptr;
                                const char* tText = c.c_str() + colon + 1;
                                clipT = std::strtof(tText, &tEnd);
                                if (tEnd == tText || *tEnd != '\0' || !std::isfinite(clipT) || clipT < 0.0f) {
                                    std::fprintf(stderr, "RELOADSEQ %d: time '%s' is not a finite number of seconds >= 0; skipped\n",
                                                 step, tText);
                                    continue;
                                }
                            }
                            if (clipName.empty()) {
                                std::fprintf(stderr, "RELOADSEQ %d: '%s' names no clip after '@'; skipped\n", step, tok.c_str());
                                continue;
                            }
                        }
                        std::string stem = "shot_seq_" + std::to_string(step) + "_" + std::to_string(sIdx);
                        if (!clipName.empty()) {
                            char tb[32];
                            std::snprintf(tb, sizeof tb, "%.3f", clipT);
                            stem += "_" + clipName + "_" + tb;
                        }
                        try {
                            apply_extracted_entry(sIdx, extract_entry(g_app->data_gw2, sIdx));
                        } catch (const std::exception& ex) {
                            std::fprintf(stderr, "RELOADSEQ %d: %u failed: %s\n", step, sIdx, ex.what());
                            continue;
                        }
                        castlemist::render::on_resize(1000, 800);
                        castlemist::render::set_show_skeleton(false);
                        castlemist::render::set_mode(castlemist::render::RenderMode::GameShader);
                        int rc = -1;
                        for (int ci = 0; ci < castlemist::render::animation_count(); ++ci)
                            if (clipName == castlemist::render::animation_name(ci)) { rc = ci; break; }
                        // -1: none asked; -2: asked for but missing; -3: capture failed.
                        if (!clipName.empty() && rc < 0) {
                            std::fprintf(stderr, "RELOADSEQ %d: %u has no clip '%s' in the Shader view (%d clips); no shader shot\n",
                                         step, sIdx, clipName.c_str(), castlemist::render::animation_count());
                            rc = -2;
                        } else {
                            castlemist::render::set_animation(rc);
                            castlemist::render::set_anim_time(clipT);
                            // The Shader view's capture returns nothing: a file that is not there
                            // afterwards (an earlier one is removed first) is the failure.
                            const std::string shaderShot = dump_path((stem + "_shader.bmp").c_str());
                            std::remove(shaderShot.c_str());
                            castlemist::render::save_screenshot(shaderShot.c_str());
                            FILE* written = std::fopen(shaderShot.c_str(), "rb");
                            const bool shotOk = written && std::fgetc(written) != EOF;
                            if (written) std::fclose(written);
                            if (!shotOk) {
                                std::fprintf(stderr, "RELOADSEQ %d: %u shader shot failed\n", step, sIdx);
                                rc = -3;
                            }
                            castlemist::render::set_animation(-1);
                        }
                        // -4: Game 1:1 not asked for (no GW2_GAMESHOT) or not built; -5: no device; -6: load failed.
                        int gc = -4;
                        if (std::getenv("GW2_GAMESHOT") && castlemist::gw2bgfxview::available()) {
                            std::string gerr;
                            if (!castlemist::gw2bgfxview::initialize(g_app->hwnd_model_bgfx)) {
                                std::fprintf(stderr, "RELOADSEQ %d: Game 1:1 did not initialise: %s\n", step,
                                             castlemist::gw2bgfxview::last_status().c_str());
                                gc = -5;
                            } else {
                                castlemist::gw2bgfxview::on_resize(1000, 800);
                                if (!castlemist::gw2bgfxview::set_model(g_app->data_gw2, sIdx, gerr)) {
                                    std::fprintf(stderr, "RELOADSEQ %d: %u did not load in Game 1:1: %s\n", step, sIdx,
                                                 gerr.c_str());
                                    gc = -6;
                                } else {
                                    gc = -1;
                                    for (int ci = 0; ci < castlemist::gw2bgfxview::animation_count(); ++ci)
                                        if (clipName == castlemist::gw2bgfxview::animation_name(ci)) { gc = ci; break; }
                                    if (!clipName.empty() && gc < 0) {
                                        std::fprintf(stderr,
                                                     "RELOADSEQ %d: %u has no clip '%s' in Game 1:1 (%d clips); no game11 shot\n",
                                                     step, sIdx, clipName.c_str(),
                                                     castlemist::gw2bgfxview::animation_count());
                                        gc = -2;
                                    } else {
                                        castlemist::gw2bgfxview::set_animation(gc);
                                        castlemist::gw2bgfxview::set_anim_time(clipT);
                                        if (!castlemist::gw2bgfxview::save_screenshot(
                                                dump_path((stem + "_game11.bmp").c_str()).c_str())) {
                                            std::fprintf(stderr, "RELOADSEQ %d: %u game11 shot failed\n", step, sIdx);
                                            gc = -3;
                                        }
                                        castlemist::gw2bgfxview::set_animation(-1);
                                    }
                                }
                            }
                        }
                        std::fprintf(stderr, "RELOADSEQ %d: %u clip '%s' shader=%d game11=%d t=%.3f\n", step, sIdx,
                                     clipName.c_str(), rc, gc, clipT);
                    }
                }
            }
        } catch (const std::exception& ex) {
            MessageBoxA(hwnd, ex.what(), "autoload failed", MB_OK);
        }
    }

    // Debug: GW2_NPCTEST=<npc id> shows a race-body NPC as the NPC window's
    // "Open model" does (cached catalogue, GW2_DAT as GW2_AUTOLOAD); with
    // GW2_MATTEST the Materials window then runs its self-test on it.
    if (const char* nt = std::getenv("GW2_NPCTEST")) {
        try {
            if (!g_app->dat_loaded) {
                const char* dat_env = std::getenv("GW2_DAT");
                load_dat_file(g_app->data_gw2,
                              dat_env && *dat_env
                                  ? dat_env
                                  : "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
                on_archive_installed();  // R20 #9: the one binding transition
                g_app->dat_loaded = true;
            }
            // As in the viewer: the Materials window is already open when the body loads.
            auto pump = [](int ms) {
                const DWORD end = GetTickCount() + static_cast<DWORD>(ms);
                while (GetTickCount() < end) {
                    MSG msg;
                    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                    Sleep(5);
                }
            };
            if (std::getenv("GW2_MATTEST")) {
                open_material_dialog(hwnd);
                pump(1500);
            }
            const bool opened = open_npc_body(static_cast<uint32_t>(std::strtoul(nt, nullptr, 10)));
            if (std::getenv("GW2_MATTEST")) pump(3000);
            if (!opened) {
                MessageBoxA(hwnd, "no body model for that NPC", "GW2_NPCTEST", MB_OK);
            } else {
                castlemist::render::on_resize(1000, 800);
                castlemist::render::save_screenshot(dump_path("shot_npc.bmp").c_str());
                if (const char* mt = std::getenv("GW2_MATTEST"))
                    run_material_selftest(dump_dir(), static_cast<uint32_t>(std::strtoul(mt, nullptr, 10)));
            }
        } catch (const std::exception& ex) {
            MessageBoxA(hwnd, ex.what(), "GW2_NPCTEST failed", MB_OK);
        }
    }

    // Debug: GW2_MAPWIN=<map fileId> loads the dat (GW2_DAT, as GW2_AUTOLOAD)
    // and opens the Map window on that map. The window itself waits until
    // every model is loaded or failed (at most 600 s), renders one 1280x720
    // frame to GW2_MAPWIN_SHOT (default shot_mapwin.bmp), writes one stats
    // line to mapwin.txt and closes the app. Everything runs through the
    // normal message loop below; nothing here blocks the UI thread.
    const bool mapwin_hook = std::getenv("GW2_MAPWIN") != nullptr;
    if (mapwin_hook) {
        const char* mw = std::getenv("GW2_MAPWIN");
        MapWinHeadless h;
        const char* shot = std::getenv("GW2_MAPWIN_SHOT");
        h.shotPath = shot && *shot ? shot : dump_path("shot_mapwin.bmp");
        h.statsPath = dump_path("mapwin.txt");
        h.quitWindow = hwnd;
        h.geometry = castlemist::ui::mapwin_shading_is_geometry(castlemist::core::env::text("GW2_MAPWIN_SHADING"));
        {
            const auto shading = castlemist::ui::mapwin_shading_from_text(castlemist::core::env::text("GW2_MAPWIN_SHADING"));
            h.shader = castlemist::render::world_shading_uses_game(shading);
            h.inGame = shading == castlemist::render::WorldShading::InGame;
        }
        // GW2_MAPWIN_FOG=on|off: the Fog toggle (on otherwise; the saved preference is not read).
        h.fog = castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_FOG"));
        h.filter = castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_FILTER"));   // the Filter toggle, as fog
        h.wind = castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_WIND"));       // and the Wind toggle
        // GW2_MAPWIN_PICTURE=low|medium|high[,-<step>...]: the last picture steps (high otherwise; the saved choice is not read).
        castlemist::ui::mapwin_picture_from_text(castlemist::core::env::text("GW2_MAPWIN_PICTURE"), h.picture, h.pictureOff);
        // GW2_MAPWIN_SKY=day|dusk|night|off and/or approx|proven, e.g. "night,proven":
        // the sky's time of day (Day otherwise) and bake (the approximate sky otherwise).
        castlemist::render::parse_world_sky(castlemist::core::env::text("GW2_MAPWIN_SKY"), h.sky, h.skyKind);
        // Minimum below 0 so that GW2_MAPWIN_TIME=0 is honoured (real() ignores values <= minimum).
        if (castlemist::core::env::is_set("GW2_MAPWIN_TIME")) {
            h.fixedTime = true;
            h.time = std::max(0.0f, castlemist::core::env::real("GW2_MAPWIN_TIME", 0.0f, -1e9f));
        }
        // GW2_MAPWIN_RUN=<seconds>: what flies has that long to do so before the shot (at most ten minutes).
        if (castlemist::core::env::is_set("GW2_MAPWIN_RUN"))
            h.run = std::min(castlemist::core::env::real("GW2_MAPWIN_RUN", 0.0f, -1e-9f), 600.0f);
        h.focusAnimated = castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "animated";
        h.focusProps = castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "props";
        h.focusZoneTree = castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "zonetree";
        h.focusHorizon = castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "horizon";
        if (castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "foliage") h.focusFoliage = 0.9f;
        if (castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "foliagemax") h.focusFoliage = 1.0f;
        if (castlemist::core::env::text("GW2_MAPWIN_FOCUS") == "forest") { h.focusFoliage = 1.0f; h.focusForest = true; }
        if (castlemist::core::env::is_set("GW2_MAPWIN_FOLIAGE_SCALE"))
            h.foliageScale = castlemist::core::env::real("GW2_MAPWIN_FOLIAGE_SCALE", 0.0f, 0.0f);
        // GW2_MAPWIN_FOLIAGE=off|colliders|all: the Foliage layer (else as a new window's; the saved preference is not read).
        h.foliage = castlemist::ui::mapwin_foliage_from_text(castlemist::core::env::text("GW2_MAPWIN_FOLIAGE"));
        // GW2_MAPWIN_EFFECTS=on: the props' particles (off otherwise).
        h.effects = castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_EFFECTS")) == 1;
        // GW2_MAPWIN_EFFECTS_MAX=<n>: what a lower limit of particles would save.
        if (castlemist::core::env::is_set("GW2_MAPWIN_EFFECTS_MAX"))
            h.effectsMost = static_cast<int>(castlemist::core::env::real("GW2_MAPWIN_EFFECTS_MAX", 0.0f, 0.0f));
        // GW2_MAPWIN_EVENT=on: the second kind of weather some zones name (off otherwise).
        h.event = castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_EVENT")) == 1;
        // GW2_MAPWIN_MARKERS=on: the world map's markers (off otherwise); =routes: only the routes.
        h.routes = castlemist::core::env::text("GW2_MAPWIN_MARKERS") == "routes";
        h.markers = h.routes || castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_MARKERS")) == 1;
        // GW2_MAPWIN_STATE=normal|all|<name>[=<state>][,...]: what is on the map (a normal day otherwise).
        h.state = castlemist::core::env::text("GW2_MAPWIN_STATE");
        // GW2_MAPWIN_SHADOWS=on: the map's baked sun shadows (off otherwise).
        h.shadows = castlemist::ui::mapwin_fog_from_text(castlemist::core::env::text("GW2_MAPWIN_SHADOWS")) == 1;
        // GW2_MAPWIN_FOLLOW=show|along|camera: Follow me (off otherwise).
        if (const auto how = castlemist::ui::mapwin_follow_from_text(castlemist::core::env::text("GW2_MAPWIN_FOLLOW"))) h.follow = static_cast<int>(*how);
        if (castlemist::core::env::is_set("GW2_MAPWIN_SHADER_RANGE"))
            h.shaderRange = castlemist::core::env::real("GW2_MAPWIN_SHADER_RANGE", 0.0f, -1.0f);
        if (castlemist::core::env::is_set("GW2_MAPWIN_SHADER_MAX"))
            h.shaderMax = static_cast<int>(castlemist::core::env::real("GW2_MAPWIN_SHADER_MAX", -1.0f, -2.0f));
        // GW2_MAPWIN_BENCH=<frames>: frames timed after the shot (default 30, 0 = none).
        if (castlemist::core::env::is_set("GW2_MAPWIN_BENCH"))
            h.benchFrames = static_cast<int>(std::max(0.0f, castlemist::core::env::real("GW2_MAPWIN_BENCH", 30.0f, -1.0f)));
        try {
            if (!g_app->dat_loaded) {
                const char* dat_env = std::getenv("GW2_DAT");
                load_dat_file(g_app->data_gw2,
                              dat_env && *dat_env
                                  ? dat_env
                                  : "C:\\Program Files (x86)\\Steam\\steamapps\\common\\Guild Wars 2\\Gw2.dat");
                on_archive_installed();  // R20 #9: the one binding transition
                g_app->dat_loaded = true;
            }
            open_map_window(hwnd, static_cast<uint32_t>(std::strtoul(mw, nullptr, 10)), &h);
        } catch (const std::exception& ex) {
            if (FILE* f = std::fopen(h.statsPath.c_str(), "wb")) {
                std::fprintf(f, "map=%s ok=0 error=\"dat: %s\"\n", mw, ex.what());
                std::fclose(f);
            }
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
    }

    // Best-effort: open the index under dumps/index/ so the browser comes up
    // already indexed against the latest Gw2.dat build (File > Open Index DB
    // overrides). Runs here -- after the window is shown and past the headless
    // GW2_* self-test hooks (which return early) -- rather than in WM_CREATE, so
    // its synchronous .dat MFT load can't abort window creation and doesn't
    // interfere with the debug hooks. Exceptions are contained.
    // (Not under GW2_MAPWIN: its synchronous dat load would only delay the
    // headless run, which needs nothing from the index.)
    startup_autoload(hwnd, mapwin_hook);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // The accelerator (Enter = Search) belongs to the main window only:
        // Enter in another top-level window (the Map window) must not search.
        const bool main_msg = msg.hwnd == hwnd || (msg.hwnd && GetAncestor(msg.hwnd, GA_ROOT) == hwnd);
        if (accel_table == nullptr || !main_msg || !TranslateAcceleratorW(hwnd, accel_table, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return shutdown_tail(static_cast<int>(msg.wParam));
}

void startup_autoload(HWND hwnd, bool mapwin_hook) {
    bool show_setup = !mapwin_hook;
    for (const char* hook : {"GW2_GALLERY", "GW2_PARTICLES", "GW2_SCENE", "GW2_AUTOLOAD", "GW2_NPCTEST"})
        show_setup = show_setup && !castlemist::core::env::is_set(hook);
    bool checking_recovery = false;
    if (!mapwin_hook) {
        try {
            if (show_setup) checking_recovery = offer_pending_index_publish(hwnd);
        } catch (const std::exception&) {
            // Manual File > Open Index DB remains available.
        }
    }
    // The data status and the setup offer look at what is open: once the index is, or none was found.
    const auto then = [hwnd, offer = show_setup && !checking_recovery] {
        request_data_status_refresh();
        if (offer) maybe_offer_setup_at_startup(hwnd);
    };
    if (mapwin_hook || checking_recovery) then();
    else try_autoload_index(hwnd, then);
    // GW2_GALLERY=ui-candidates opens the Texture Gallery on the window-art
    // filter; GW2_GALLERY_SHOT=<png> captures it once the view settles
    // (GW2_GALLERY_QUIT: then closes the app).
    if (castlemist::core::env::is_set("GW2_GALLERY") && !mapwin_hook)
        open_texture_gallery(hwnd, castlemist::core::env::text("GW2_GALLERY").c_str());
    // GW2_PARTICLES=<fileId> opens the Particle Browser on that model (GW2_PARTICLES_SOLO,
    // GW2_PARTICLES_SHOT=<png>, GW2_PARTICLES_QUIT: a headless shot of window + preview).
    if (castlemist::core::env::is_set("GW2_PARTICLES") && !mapwin_hook) open_particle_browser(hwnd);
}

int shutdown_tail(int exit_code) {
    // Even the forced exit below must not interrupt replacements between the
    // first file move and the marker update. No UI callbacks are needed here.
    cancel_unity_export();
    wait_unity_export();
    // The guess worker was stopped and joined in WM_DESTROY; again here (a no-op
    // then) so no return path below can reach static teardown with it running.
    stop_name_guesses();
    // The release-dating job (asset_ages_ui.cpp): WM_DESTROY cancelled it and waited
    // briefly; join one still finishing a step before static teardown.
    finish_asset_ages_on_shutdown();
    // Normal close has joined the index worker before destroying the window.
    // Wait here for the content-map and name-download workers owned by the app.
    finish_index_worker_on_shutdown();
    cancel_names_download();
    stop_map_names();
    stop_map_pictures();
    // Map window threads stop once the window's WM_DESTROY bumps the
    // generation (model workers between models); give them a moment so none
    // is still running into process teardown.
    // The setup window's workers likewise: the template generator was cancelled when the
    // window closed with the main window; a Gw2.dat being read cannot be, so like a map
    // load it may outlast the wait (and the process then ends below without teardown).
    const bool map_workers_done = mapwin_wait_workers(3000);
    const bool setup_workers_done = setup_wizard_wait_workers(2000);
    bool shared_jobs_done = false;
    for (const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);;) {
        // Nor can an emote's race body being built (shell_emote_session.cpp) be interrupted.
        shared_jobs_done = !content_map_worker_running() && !names_download_running() && !map_names_worker_running() &&
                           !map_pictures_worker_running() &&
                           shell::emote_wait_workers(0);
        if (shared_jobs_done || std::chrono::steady_clock::now() >= until) break;
        Sleep(10);
    }
    // The entry read and the Structure tab's read use the struct template and the archive.
    const bool reads_done = finish_entry_reads(2000);
    // A look for a new version (shell_new_version.h) is not waited for.
    const bool workers_done = map_workers_done && setup_workers_done && shared_jobs_done && reads_done && shell::new_version_idle();
    // A world or skybox export is cancelled (WM_CLOSE asked first) and given a
    // moment to stop. Unity worlds wait through their marker update even
    // past this deadline. An ordinary world export still inside
    // load_world or Blender's last file cannot be, so the process ends below
    // without CRT teardown, which also closes Blender's kill-on-close job
    // (review I5). A skybox export stops at its next file or wait for a held
    // one (R24 M1), so in the normal case it is joined here.
    cancel_world_export();
    cancel_skybox_export();
    const auto export_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5000);
    const auto ms_left = [&] {
        return static_cast<int>(std::max<long long>(
            0, std::chrono::duration_cast<std::chrono::milliseconds>(export_deadline - std::chrono::steady_clock::now())
                   .count()));
    };
    const bool world_done = wait_world_export(ms_left());
    const bool sky_done = wait_skybox_export(ms_left());
    // A model's, a character's or an NPC's export has a thread of its own that nothing joins.
    for (const ExportJobView& v : export_job_views()) cancel_export_job(v.id);   // those that can be
    const bool jobs_done = wait_export_jobs(ms_left());
    // Its cancel was asked at WM_DESTROY; a moment at least, to take its unfinished files away.
    const bool atlas_done = wait_atlas_export(std::max(ms_left(), 1500));
    const bool export_done = world_done && sky_done && jobs_done && atlas_done;
    OleUninitialize();
    if (!workers_done || !export_done) {
        // A Map window thread is still inside load_world (or one model load),
        // or a shared job still runs (a content map build or a name request).
        // Returning would destroy what it uses; end the process here instead.
        castlemist::core::end_process(exit_code);
    }
    return exit_code;
}

} // namespace castlemist::ui
