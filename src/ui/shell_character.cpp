/// @file
/// @brief The Character Ripper behind the shell's window, its key manager and its
///        look editor (castlemist/ui/shell_character.h).
///
/// Ported from character_dialog.cpp, character_keys_dialog.cpp and
/// look_dialog.cpp: the same calls into castlemist::character and
/// castlemist::ripper, the same status lines, the same key rules (R10, R12,
/// T09b-F04). Results come back through the tool's ToolWorker, which drops them
/// when the tool is gone, so nothing here is posted as a pointer.

#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/shell_character.h"

#include "detail/app_state.h"
#include "detail/character_state.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <tuple>

#include "castlemist/character/fetch.h"
#include "castlemist/character/key_source.h"
#include "castlemist/character/key_store.h"
#include "castlemist/character/manifest_json.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/infusion.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/piece_export.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_tools.h"

namespace castlemist::ui::shell {
namespace {

namespace ch = castlemist::character;
namespace rp = castlemist::ripper;

constexpr int kPreviewJob = 1, kPhotoJob = 2;
constexpr float kSliderReach = 0.005f;   // inches: a slider that moves the face less than this does nothing to see
constexpr UINT_PTR kPreviewTimer = 1;
const char* const kTabNames[RipperTool::kLookTabs] = {"Face", "Hair", "Ears", "Pattern", "Face details", "Beard"};
const char* const kPick[RipperTool::kLookTabs] = {"a face", "a hair style", "the ears", "a pattern", "", "a beard"};
const char* const kColourNames[RipperTool::kColours] = {"Skin", "Hair", "Hair 2", "Eyes", "Pattern", "Glow"};

std::function<std::unique_ptr<ch::HttpClient>()> g_http;

std::unique_ptr<ch::HttpClient> make_http() {
    if (g_http) return g_http();
    return std::make_unique<ch::WinHttpClient>();
}

// For fetches while the content map is missing or still building: the shared
// cmap must not be read from a worker while the build thread writes it.
struct NoMapLookup final : ch::AssetLookup {
    bool built() const override { return false; }
    std::vector<uint32_t> skin_assets(uint32_t) const override { return {}; }
    std::optional<uint32_t> item_skin(uint32_t) const override { return std::nullopt; }
    uint64_t skin_token(uint32_t) const override { return 0; }
};

// Holds the shared content map for as long as a job that reads it exists, run or not.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

bool have_dat() { return g_app && g_app->dat_loaded; }
bool have_map() { return !content_map_building() && content_map_current(); }

uint32_t rgb_of(const std::array<uint8_t, 3>& c) { return (uint32_t(c[0]) << 16) | (uint32_t(c[1]) << 8) | c[2]; }

std::string dyes_text(const ch::ManifestPiece& p) {
    std::string out;
    for (const ch::ManifestDye& d : p.dyes) {
        if (!out.empty()) out += ", ";
        if (!d.known) {
            out += d.color_name.empty() ? "?" : d.color_name + " ?";
            continue;
        }
        char hex[16];
        std::snprintf(hex, sizeof hex, " #%02X%02X%02X", d.rgb[0], d.rgb[1], d.rgb[2]);
        out += d.color_name + hex;
    }
    return out;
}

// ---- the key field ---------------------------------------------------------------------

const wchar_t* const kFieldClass = L"Gw2ToolKeyField";

// A borderless password EDIT in a host of the window's colours: the host answers
// WM_CTLCOLOREDIT, which the edit sends to its parent.
struct KeyField {
    HWND host = nullptr, edit = nullptr;
    HBRUSH brush = nullptr;
    HFONT font = nullptr;
    COLORREF bg = RGB(0x15, 0x17, 0x1c), text = RGB(0xe6, 0xe8, 0xee);

    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<KeyField*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (msg) {
        case WM_NCCREATE:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
            break;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC:
            if (self) {
                SetTextColor(reinterpret_cast<HDC>(wparam), self->text);
                SetBkColor(reinterpret_cast<HDC>(wparam), self->bg);
                return reinterpret_cast<LRESULT>(self->brush);
            }
            break;
        case WM_ERASEBKGND:
            if (self && self->brush) {
                RECT r;
                GetClientRect(hwnd, &r);
                FillRect(reinterpret_cast<HDC>(wparam), &r, self->brush);
                return 1;
            }
            break;
        case WM_SIZE:
            if (self && self->edit) MoveWindow(self->edit, 0, 0, LOWORD(lparam), HIWORD(lparam), TRUE);
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }

    void create(HWND top) {
        const HINSTANCE inst = g_hinstance ? g_hinstance : GetModuleHandleW(nullptr);
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = proc;
            wc.hInstance = inst;
            wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
            wc.lpszClassName = kFieldClass;
            RegisterClassW(&wc);
            registered = true;
        }
        brush = CreateSolidBrush(bg);
        host = CreateWindowExW(0, kFieldClass, L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 10, 10, top, nullptr, inst, this);
        if (!host) return;
        edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, 0, 0, 10, 10,
                               host, nullptr, inst, nullptr);
        const UINT dpi = GetDpiForWindow(top);
        font = CreateFontW(-MulDiv(13, static_cast<int>(dpi ? dpi : 96), 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        SendMessageW(edit, EM_SETPASSWORDCHAR, static_cast<WPARAM>(L'\x25CF'), 0);
        SendMessageW(edit, EM_SETLIMITTEXT, 256, 0);
    }

    // The field's text, wiped where it stood (T09b-F04), then the control and the brush.
    void destroy() {
        if (edit) {
            const int n = GetWindowTextLengthW(edit);
            if (n > 0) SetWindowTextW(edit, std::wstring(static_cast<size_t>(n), L' ').c_str());
            SetWindowTextW(edit, L"");
        }
        if (host && IsWindow(host)) DestroyWindow(host);
        host = edit = nullptr;
        if (brush) DeleteObject(brush);
        if (font) DeleteObject(font);
        brush = nullptr;
        font = nullptr;
    }
};

std::wstring window_text(HWND h) {
    const int n = GetWindowTextLengthW(h);
    std::wstring w(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(h, w.data(), n + 1);
    w.resize(static_cast<size_t>(n));
    return w;
}

std::string trimmed(std::string s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    std::string out = a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    ch::secure_wipe(s);
    return out;
}

} // namespace

void set_ripper_http(std::function<std::unique_ptr<ch::HttpClient>()> factory) { g_http = std::move(factory); }

namespace {

// The API's answers read from files: which file by the request's path alone (one
// character, one account), 404 for anything else.
struct FixtureHttp final : ch::HttpClient {
    std::filesystem::path dir;
    explicit FixtureHttp(std::filesystem::path d) : dir(std::move(d)) {}
    ch::HttpResponse get(const std::string& url, const ch::Headers&) override {
        const char* name = url.find("/v2/tokeninfo") != std::string::npos        ? "tokeninfo.json"
                           : url.find("/equipmenttabs") != std::string::npos     ? "equipmenttabs.json"
                           : url.find("/core") != std::string::npos              ? "core.json"
                           : url.find("/v2/characters") != std::string::npos     ? "characters.json"
                           : url.find("/v2/items?") != std::string::npos         ? "items.json"
                           : url.find("/v2/skins?") != std::string::npos         ? "skins.json"
                           : url.find("/v2/colors?") != std::string::npos        ? "colors.json"
                           : url.find("/v2/account/skins") != std::string::npos   ? "account_skins.json"
                           : url.find("/v2/account/outfits") != std::string::npos ? "account_outfits.json"
                                                                                 : nullptr;
        if (name) {
            std::ifstream f(dir / name, std::ios::binary);
            if (f) return {200, std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()), ""};
        }
        return {404, "{\"text\":\"no such route\"}", ""};
    }
};

} // namespace

void use_ripper_fixture(const std::string& dir) {
    set_ripper_http([dir] { return std::make_unique<FixtureHttp>(std::filesystem::path(dir)); });
}

// ======================================================================== keys ==

struct KeysTool::Impl {
    ch::KeyStore store;
    KeyField field;
};

bool KeysTool::prepare(HWND owner) {
    if (!prepare_api_keys(owner)) return false;   // R12: no editor over keys that are not moved yet
    ch::KeyStore probe;
    std::string err;
    if (!ch::load_keys(probe, ui_key_paths(), &err)) {
        MessageBoxW(owner, (utf8_to_wide(err) + L"\n\nFix or delete the file, then try again.").c_str(), L"castlemist",
                    MB_ICONERROR);
        return false;
    }
    probe.clear();
    return true;
}

KeysTool::KeysTool(HWND top) : impl_(std::make_unique<Impl>()) {
    std::string err;
    if (!ch::load_keys(impl_->store, ui_key_paths(), &err)) message_ = err;
    if (top) impl_->field.create(top);
}

KeysTool::~KeysTool() {
    impl_->field.destroy();
    impl_->store.clear();   // wiped; reloaded from the file when the window opens again
}

std::vector<std::string> KeysTool::names() const {
    std::vector<std::string> out;
    for (const ch::ApiKey& k : impl_->store.list()) out.push_back(k.name);
    return out;
}

void KeysTool::say(std::string message) {
    message_ = std::move(message);
    if (on_change) on_change();
}

void KeysTool::select(int row) {
    const auto& list = impl_->store.list();
    remove_asked_.clear();
    if (row < 0 || static_cast<size_t>(row) >= list.size()) {
        selected_ = -1;
        return say({});
    }
    selected_ = row;
    name_ = list[static_cast<size_t>(row)].name;
    if (impl_->field.edit) {
        std::wstring wkey = utf8_to_wide(list[static_cast<size_t>(row)].key);
        SetWindowTextW(impl_->field.edit, wkey.c_str());
        ch::secure_wipe(wkey);
    }
    say({});
}

void KeysTool::show_key(bool on) {
    shown_ = on;
    if (HWND e = impl_->field.edit) {
        SendMessageW(e, EM_SETPASSWORDCHAR, on ? 0 : static_cast<WPARAM>(L'\x25CF'), 0);
        InvalidateRect(e, nullptr, TRUE);
    }
    if (on_change) on_change();
}

// Writes the store and tells the Character Ripper to refresh its key list. R12: a refused save
// (the keys changed in another window meanwhile, or the file cannot be read) reloads the list
// from the file, so the next change starts from what is saved.
bool KeysTool::persist() {
    std::string err;
    if (!ch::save_keys(impl_->store, ui_key_paths(), &err)) {
        std::string reload_err;
        const bool reloaded = ch::load_keys(impl_->store, ui_key_paths(), &reload_err);
        selected_ = -1;
        say(err + (reloaded ? " The list now shows the keys as they are saved." : " " + reload_err));
        return false;
    }
    if (on_keys_changed) on_keys_changed();
    request_data_status_refresh();
    return true;
}

void KeysTool::save() {
    remove_asked_.clear();
    std::string name = trimmed(name_), key;
    if (impl_->field.edit) {
        // Trim spaces: a key pasted from the ArenaNet page often carries a trailing one.
        // The intermediate copies are wiped: the key field goes through here (T09b-F04).
        std::wstring w = window_text(impl_->field.edit);
        std::string s = wide_to_utf8(w);
        ch::secure_wipe(w);
        key = trimmed(std::move(s));
    }
    if (name.empty() || key.empty()) {
        ch::secure_wipe(key);
        return say("Enter both a name and an API key.");
    }
    impl_->store.add(name, key);
    ch::secure_wipe(key);
    if (!persist()) return;
    const auto& list = impl_->store.list();
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i].name == name) selected_ = static_cast<int>(i);
    name_ = name;
    say("Saved \"" + name + "\".");
}

void KeysTool::rename() {
    remove_asked_.clear();
    const auto& list = impl_->store.list();
    const std::string from = selected_ >= 0 && static_cast<size_t>(selected_) < list.size() ? list[static_cast<size_t>(selected_)].name
                                                                                           : std::string();
    const std::string to = trimmed(name_);
    if (from.empty() || to.empty()) return say("Select a key, type its new name, then Rename.");
    if (!impl_->store.rename(from, to)) return say("A key with that name already exists.");
    if (!persist()) return;
    for (size_t i = 0; i < impl_->store.list().size(); ++i)
        if (impl_->store.list()[i].name == to) selected_ = static_cast<int>(i);
    name_ = to;
    say("Renamed to \"" + to + "\".");
}

void KeysTool::remove() {
    const auto& list = impl_->store.list();
    if (selected_ < 0 || static_cast<size_t>(selected_) >= list.size()) return say("Select a key first.");
    const std::string name = list[static_cast<size_t>(selected_)].name;
    if (remove_asked_ != name) {
        remove_asked_ = name;
        return say("Remove the key \"" + name + "\"? Click Remove again to remove it.");
    }
    remove_asked_.clear();
    impl_->store.remove(name);
    if (!persist()) return;
    selected_ = -1;
    name_.clear();
    if (impl_->field.edit) SetWindowTextW(impl_->field.edit, L"");
    say("Removed \"" + name + "\".");
}

void KeysTool::place_field(const RECT& r) {
    if (HWND h = impl_->field.host)
        SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void KeysTool::hide_field() {
    if (HWND h = impl_->field.host; h && IsWindowVisible(h)) ShowWindow(h, SW_HIDE);
}

void KeysTool::set_field_colors(uint32_t background_rgb, uint32_t text_rgb) {
    KeyField& f = impl_->field;
    f.bg = RGB((background_rgb >> 16) & 255, (background_rgb >> 8) & 255, background_rgb & 255);
    f.text = RGB((text_rgb >> 16) & 255, (text_rgb >> 8) & 255, text_rgb & 255);
    if (f.brush) DeleteObject(f.brush);
    f.brush = CreateSolidBrush(f.bg);
    if (f.host) RedrawWindow(f.host, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void KeysTool::focus_field() {
    if (impl_->field.edit) SetFocus(impl_->field.edit);
}

HWND KeysTool::field() const { return impl_->field.edit; }

void KeysTool::set_field_text(const std::wstring& text) {
    if (impl_->field.edit) SetWindowTextW(impl_->field.edit, text.c_str());
}

// ====================================================================== ripper ==

struct RipperTool::Impl {
    ch::KeyStore keys;
    RipperState st;                // names / shown character / their key
    unsigned request = 0;          // newest request id; stale results are dropped
    // R10: the key of the characters-list request in flight, kept on the UI thread; the
    // completion carries only the request id, so a result still queued when the tool closes
    // holds no key.
    PendingKey pending_key;
    std::map<std::string, std::vector<rp::ImageRgba>> thumbs;   // by thumbnail key
    unsigned thumbs_request = 0;
    unsigned preview_gen = 0;
    // Keeps the character's models and textures: a change reads only what is new.
    std::shared_ptr<rp::CharacterComposer> composer = std::make_shared<rp::CharacterComposer>();
    std::shared_ptr<std::atomic<bool>> preview_stop;   // stops the newest preview when a newer one comes
    std::shared_ptr<std::atomic<bool>> photo_stop;     // and the moves a photo waits for
    std::shared_ptr<const ModelPreview> model;
    std::map<std::string, float> model_sliders;   // the face-detail values `model` is drawn with
    std::map<std::string, float> slider_reach;   // rp::face_slider_reach of `model`; empty: not known yet
    std::shared_ptr<const rp::FaceRig> face_rig;  // the sliders of the character on show; null: not known yet
    bool posing = false;           // a pose_face task is in flight
    rp::AssemblyReport report;     // `model`'s; fill_parts reads it
    bool report_weapons = true;    // composed with weapons
    std::vector<std::string> taken_off;   // pieces the View page took off for `model`: the file has them
    std::string model_of;          // the character `model` shows: its next composition keeps the view
    std::vector<std::string> no_names;
    ToolWorker worker;             // last: its results use everything above
};

RipperTool::RipperTool(HWND top) : impl_(std::make_unique<Impl>()) {
    if (top) surface_ = ModelSurface::create(top);
    dress_ = std::make_unique<DressTool>(DressTool::Host{make_http, [this] { return impl_->st.current_key; }});
    dress_->on_look = [this] {
        emit(View);
        request_preview(true);
    };
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kPreviewTimer) load_preview();
    };
    impl_->worker.on_content_map = [this] {
        set_status("Content map built.");
        if (impl_->st.current) fetch_character(impl_->st.current->manifest.tab_id);
    };
}

RipperTool::~RipperTool() {
    // T09b-F04: no key outlives the tool; both are reloaded when it opens again.
    impl_->pending_key.clear();
    ch::secure_wipe(impl_->st.current_key);
    impl_->keys.clear();
}

void RipperTool::emit(unsigned changes) {
    if (on_change) on_change(changes);
}

void RipperTool::set_status(std::string s) {
    status_ = std::move(s);
    emit(Status);
}

void RipperTool::set_busy(bool on) {
    busy_ = on;
    emit(Status);
}

const std::vector<std::string>& RipperTool::characters() const { return impl_->st.names; }

bool RipperTool::has_character() const { return impl_->st.current.has_value(); }

std::string RipperTool::title() const {
    if (!impl_->st.current) return {};
    const ch::CharacterManifest& m = impl_->st.current->manifest;
    return m.name + " - " + m.race + " " + m.gender + " " + m.profession;
}

// ---- keys ------------------------------------------------------------------------------

void RipperTool::start(HWND owner) {
    prepare_api_keys(owner);   // KEY1: any question goes over the visible main window, before this one shows
    reload_keys();
    if (!impl_->keys.list().empty())
        set_status("Pick a key and click Fetch characters. (Goes online: api.guildwars2.com only.)");
    if (std::wstring warn = data_status_export_warning(data_status_rows()); !warn.empty()) set_status(wide_to_utf8(warn));
}

void RipperTool::reload_keys() {
    const std::string keep = key_ >= 0 && static_cast<size_t>(key_) < key_names_.size() ? key_names_[static_cast<size_t>(key_)]
                                                                                       : std::string();
    key_names_.clear();
    key_ = -1;
    // KEY1: a plain api_keys.json moves into the protected store first (start asks before this
    // runs). R12: while that move has failed, no saved key is listed.
    if (!api_keys_ready()) {
        impl_->keys.clear();
        emit(Keys);
        return set_status("Saved API keys are not available: moving them into encrypted storage failed. Open "
                          "Manage keys to try again.");
    }
    std::string err;
    if (!ch::load_keys(impl_->keys, ui_key_paths(), &err)) {
        emit(Keys);
        return set_status(err);
    }
    int i = 0;
    for (const ch::ApiKey& k : impl_->keys.list()) {
        key_names_.push_back(k.name);
        if (k.name == keep) key_ = i;
        ++i;
    }
    if (key_ < 0 && !key_names_.empty()) key_ = 0;
    emit(Keys);
    if (key_names_.empty()) set_status("No API keys saved yet - click Manage keys... to add one.");
}

void RipperTool::select_key(int row) {
    if (row < 0 || static_cast<size_t>(row) >= key_names_.size()) return;
    key_ = row;
    emit(Keys);
}

// ---- workers ---------------------------------------------------------------------------

void RipperTool::fetch_characters() {
    Impl& im = *impl_;
    if (busy_) return;
    if (key_ < 0 || static_cast<size_t>(key_) >= im.keys.list().size())
        return set_status("Pick an API key first (Manage keys... to add one).");
    std::string key = im.keys.list()[static_cast<size_t>(key_)].key;
    const unsigned req = ++im.request;
    // The UI keeps the key this request adopts on success (R10); the task's own copy goes to
    // Gw2Api, which wipes it (T09b-F04), and its result carries no key.
    im.pending_key.start(req, key);
    set_busy(true);
    set_status("Checking the key and fetching characters...");
    im.worker.run([this, key = std::move(key), req]() mutable -> ToolWorker::Done {
        std::vector<std::string> names;
        std::string error;
        try {
            std::unique_ptr<ch::HttpClient> http = make_http();
            ch::Gw2Api api(*http, std::move(key));
            std::vector<std::string> missing = ch::missing_scopes(api.token_info());
            if (!missing.empty()) {
                std::string list;
                for (const std::string& m : missing) list += (list.empty() ? "" : ", ") + m;
                error = "Key is missing scopes: " + list + ". Add them at account.arena.net/applications.";
            } else {
                names = api.character_names();
            }
        } catch (const std::exception& e) {
            error = e.what();
        }
        return [this, req, names = std::move(names), error = std::move(error)]() mutable {
            Impl& im = *impl_;
            if (req != im.request) return;
            std::optional<std::string> key = im.pending_key.take(req);
            if (!key) return;   // not the request this tool started
            busy_ = false;
            im.st.names_done(*key, std::move(names), error);
            ch::secure_wipe(*key);
            character_ = -1;
            fetched();
            emit(Characters);
            set_status(error.empty() ? std::to_string(im.st.names.size()) + " characters - pick one." : error);
        };
    });
}

void RipperTool::select_character(int row) {
    if (busy_ || row < 0 || static_cast<size_t>(row) >= impl_->st.names.size()) return;
    character_ = row;
    emit(Characters);
    fetch_character(std::nullopt);
}

void RipperTool::select_tab(int row) {
    Impl& im = *impl_;
    if (busy_ || !im.st.current || row < 0 || static_cast<size_t>(row) >= im.st.current->tabs.size()) return;
    fetch_character(im.st.current->tabs[static_cast<size_t>(row)].tab);
}

void RipperTool::fetch_character(std::optional<int> tab) {
    Impl& im = *impl_;
    if (character_ < 0 || static_cast<size_t>(character_) >= im.st.names.size() || im.st.current_key.empty()) return;
    const std::string name = im.st.names[static_cast<size_t>(character_)];
    const CmapEnsure map = g_app ? ensure_content_map(im.worker.window()) : CmapEnsure::NeedDat;
    const bool had_map = map == CmapEnsure::Ready;
    std::string key = im.st.current_key;
    const unsigned req = ++im.request;
    set_busy(true);
    set_status("Fetching " + name + "...");
    // Hold the shared map for the whole fetch so a rebuild can't clear it under us.
    std::shared_ptr<MapReader> reader = had_map ? std::make_shared<MapReader>() : nullptr;
    const std::string dat = have_dat() ? g_app->data_gw2.file_info.file_path : std::string();
    im.worker.run([this, key = std::move(key), name, tab, req, had_map, reader, dat]() mutable -> ToolWorker::Done {
        std::optional<ch::FetchResult> result;
        std::string error;
        try {
            std::unique_ptr<ch::HttpClient> http = make_http();
            ch::Gw2Api api(*http, std::move(key));   // wiped with `api`
            ch::CmapAssetLookup cmap_assets;
            NoMapLookup no_map;
            const ch::AssetLookup& assets = had_map ? static_cast<const ch::AssetLookup&>(cmap_assets) : no_map;
            result = ch::fetch_character(api, name, tab, assets);
            rp::show_worn_infusion(result->manifest, result->infusions, dat);
        } catch (const std::exception& e) {
            error = e.what();
        }
        reader.reset();
        return [this, req, had_map, result = std::move(result), error = std::move(error)]() mutable {
            Impl& im = *impl_;
            if (req != im.request) return;
            busy_ = false;
            im.st.fetch_done(std::move(result), error);
            fetched();
            if (!error.empty()) return set_status(error);
            size_t ok = 0;
            const ch::CharacterManifest& m = im.st.current->manifest;
            for (const ch::ManifestPiece& p : m.pieces) ok += p.status == ch::PieceStatus::Ok;
            std::string s = m.name + " - " + m.race + " " + m.gender + " " + m.profession + ": " + std::to_string(ok) + " of " +
                            std::to_string(m.pieces.size()) + " pieces resolved to models.";
            if (!had_map) s += " Content map not built - models unavailable (Build map).";
            set_status(s);
        };
    });
}

void RipperTool::show_character(ch::FetchResult result) {
    Impl& im = *impl_;
    ++im.request;
    if (std::find(im.st.names.begin(), im.st.names.end(), result.manifest.name) == im.st.names.end())
        im.st.names.push_back(result.manifest.name);
    character_ = static_cast<int>(std::find(im.st.names.begin(), im.st.names.end(), result.manifest.name) - im.st.names.begin());
    im.st.fetch_done(std::move(result), {});
    emit(Characters);
    fetched();
}

// What a new (or dropped) character changes: the rows, its saved look, the look pictures,
// the physiques and the preview.
void RipperTool::fetched() {
    Impl& im = *impl_;
    fill_rows();
    im.thumbs.clear();
    ++im.thumbs_request;
    shown_key_thumbs_.clear();
    pending_key_thumbs_.clear();
    palette_target_ = -1;
    physique_count_ = 0;
    im.slider_reach.clear();   // the last character's
    im.face_rig.reset();
    dress_->set_character(im.st.current ? &im.st.current->manifest : nullptr);
    look_ = saved_look_ = ch::CharacterLook{};
    parts_.clear();
    if (im.st.current) {
        const ch::CharacterManifest& m = im.st.current->manifest;
        // The character's saved look, through the look store (never read here directly).
        ch::LookStore store;
        std::string err;
        if (store.load(ch::default_look_file(), &err)) look_ = saved_look_ = store.get(m.name).value_or(ch::CharacterLook{});
        if (have_dat()) {
            im.worker.run([this, req = im.request, manifest = m, dat = g_app->data_gw2.file_info.file_path]() -> ToolWorker::Done {
                std::string err;
                const int n = rp::physique_count(manifest, dat, &err);
                return [this, req, n] {
                    if (req != impl_->request) return;
                    physique_count_ = n;
                    emit(Look);
                };
            });
        }
    }
    emit(Pieces | Look | Options | Palette | Status);
    if (look_tab_ != kFaceDetailsTab) start_thumbs(/*quiet=*/true);
    request_preview(true);
}

void RipperTool::fill_rows() {
    Impl& im = *impl_;
    pieces_.clear();
    tab_names_.clear();
    tab_ = -1;
    piece_ = -1;
    if (!im.st.current) return;
    int i = 0;
    for (const ch::TabSummary& t : im.st.current->tabs) {
        std::string label = "Tab " + std::to_string(t.tab);
        if (!t.name.empty()) label += ": " + t.name;
        if (t.is_active) label += " (active)";
        tab_names_.push_back(label);
        if (t.tab == im.st.current->manifest.tab_id) tab_ = i;
        ++i;
    }
    if (tab_ < 0 && !tab_names_.empty()) tab_ = 0;
    for (const ch::ManifestPiece& p : im.st.current->manifest.pieces) {
        PieceRow r;
        r.slot = p.slot;
        r.item = p.item_name.empty() ? "#" + std::to_string(p.item_id) : p.item_name;
        r.skin = p.skin_id ? (p.skin_name.empty() ? "#" + std::to_string(p.skin_id) : p.skin_name) : std::string();
        r.dyes = dyes_text(p);
        r.status = ch::to_string(p.status);
        r.ok = p.status == ch::PieceStatus::Ok;
        for (const ch::ManifestDye& d : p.dyes)
            if (d.known) r.dye_rgb.push_back(rgb_of(d.rgb));
        pieces_.push_back(std::move(r));
    }
}

// ---- buttons ---------------------------------------------------------------------------

void RipperTool::open_model() {
    Impl& im = *impl_;
    if (!im.st.current || piece_ < 0 || static_cast<size_t>(piece_) >= im.st.current->manifest.pieces.size())
        return set_status("Select a row first.");
    const ch::ManifestPiece& p = im.st.current->manifest.pieces[static_cast<size_t>(piece_)];
    if (p.status != ch::PieceStatus::Ok || p.file_ids.empty())
        return set_status(std::string("That piece has no model (") + ch::to_string(p.status) + ").");
    const ch::CharacterManifest& worn = im.st.current->manifest;
    uint32_t mesh = castlemist::ripper::piece_model_file(p, worn.race + worn.gender);  // a cape: this race's
    for (const auto& [slot, m] : im.st.exported_mesh)
        if (slot == p.slot && m) mesh = m;   // the race/gender model once an export resolved it
    navigate_to_file_id(mesh);
}

std::string RipperTool::export_blocker() const {
    if (!impl_->st.current) return "Fetch a character first.";
    if (!have_dat()) return "Open Gw2.dat first (File > Open) - the models and textures come from it.";
    if (busy_) return "Wait for the work in progress to finish.";
    if (const std::string why = dress_->blocker(); !why.empty()) return why;
    return {};
}

std::wstring RipperTool::file_name() const {
    return impl_->st.current ? file_safe_name(utf8_to_wide(impl_->st.current->manifest.name)) : std::wstring();
}

void RipperTool::save_manifest(const std::wstring& path) {
    if (!impl_->st.current) return set_status("Fetch a character first.");
    if (const std::string why = dress_->blocker(); !why.empty()) return set_status(why);
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    out << ch::manifest_to_json(dressed_manifest()).dump(2) << '\n';
    set_status((out ? "Saved " : "Could not write ") + wide_to_utf8(path));
}

namespace {
std::string after(const std::string& note) { return note.empty() ? note : " " + note; }

// What of the infusion is not in the file.
std::string infusion_note(const rp::AssemblyReport& r) {
    std::string out;
    for (const std::string& n : r.infusion_notes) out += after(n);
    return out;
}
} // namespace

// Exports every piece of the shown character into a folder the user picked.
void RipperTool::export_pieces(const std::wstring& folder) {
    Impl& im = *impl_;
    if (const std::string why = export_blocker(); !why.empty()) return set_status(why);
    const std::string dir = wide_to_utf8(folder);
    const std::string dat_path = g_app->data_gw2.file_info.file_path;
    ch::CharacterManifest manifest = dressed_manifest();
    // Open model is about the worn pieces: what the look or its outfit put on is not theirs.
    std::vector<std::string> as_worn;
    for (const ch::ManifestPiece& p : im.st.current->manifest.pieces)
        for (const ch::ManifestPiece& q : manifest.pieces)
            if (q.slot == p.slot && q.skin_id == p.skin_id) as_worn.push_back(p.slot);
    const unsigned req = ++im.request;
    set_busy(true);
    set_status("Exporting " + std::to_string(manifest.pieces.size()) + " pieces to " + dir + "...");
    const ExportJob job = begin_export_job(ExportOwner::Character, "Pieces export: " + manifest.name, true);
    job->next("Saving the pieces");
    im.worker.run([this, req, manifest = std::move(manifest), as_worn = std::move(as_worn), dat_path, dir, job]() mutable -> ToolWorker::Done {
        rp::CharacterExportReport report;
        try {
            report = rp::export_character(manifest, dat_path, dir, job.get());
        } catch (const std::exception& e) {   // never let a bad texture or full disk take the app down
            report.error = std::string("Export failed: ") + e.what();
        }
        const bool cancelled = job->cancelled() && !report.error.empty();
        job->finish();
        return [this, req, dir, cancelled, as_worn = std::move(as_worn), report = std::move(report)] {
            Impl& im = *impl_;
            busy_ = false;
            if (cancelled) return set_status("Export cancelled. The pieces saved so far are in " + dir + ".");
            if (!report.error.empty()) return set_status(report.error);
            if (req == im.request) {
                im.st.exported_mesh.clear();
                for (const auto& [slot, pr] : report.pieces)
                    if (std::find(as_worn.begin(), as_worn.end(), slot) != as_worn.end()) im.st.exported_mesh.emplace_back(slot, pr.ok ? pr.mesh : 0);
            }
            set_status("Exported " + std::to_string(report.exported()) + " of " + std::to_string(report.pieces.size()) +
                       " pieces to " + dir + " (details: export_report.json)." + after(report.note));
        };
    });
}

rp::AssemblyOptions RipperTool::assembly_options(bool vrchat) const {
    rp::AssemblyOptions opt;
    if (vrchat) opt.weapons = rp::WeaponPlacement::None;   // an avatar, not a loadout
    opt.hide_covered_body = !vrchat && hide_covered_;
    if (!impl_->st.current) return opt;
    const ch::CharacterManifest& m = impl_->st.current->manifest;
    // The look, resolved here: palettes are read on the UI thread only.
    if (have_map()) rp::apply_look(opt, look_, m.race, m.gender);
    else {
        // No colours without the content map; the rest of the look does not need it.
        opt.face = look_.face, opt.hair = look_.hair, opt.ears = look_.ears, opt.pattern = look_.pattern;
        opt.beard = look_.beard, opt.physique = look_.physique, opt.face_sliders = look_.sliders;
    }
    return opt;
}

// The character as body.glb + one file per piece (default), or as one combined .glb when
// "Combine into one file" is on.
void RipperTool::export_character(const std::wstring& target) {
    Impl& im = *impl_;
    if (const std::string why = export_blocker(); !why.empty()) return set_status(why);
    const bool combined = combine_;
    // Separate: the character's own subfolder (body.glb, 01_Coat_...).
    const std::string out = wide_to_utf8(combined ? target : target + L"\\" + file_name());
    const std::string dat_path = g_app->data_gw2.file_info.file_path;
    ch::CharacterManifest manifest = dressed_manifest();
    rp::AssemblyOptions opt = assembly_options(false);
    ++im.request;
    set_busy(true);
    set_status("Assembling " + manifest.name + "...");
    const ExportJob job = begin_export_job(ExportOwner::Character, "Character export: " + manifest.name, true);
    job->next("Building the character");
    opt.cancel = job->cancel_flag();   // the worker holds the job
    im.worker.run([this, manifest = std::move(manifest), dat_path, out, combined, opt, job]() -> ToolWorker::Done {
        rp::AssemblyReport report;
        try {
            report = combined ? rp::assemble_character(manifest, dat_path, out, opt)
                              : rp::assemble_character_separate(manifest, dat_path, out, opt);
        } catch (const std::exception& e) {
            report.error = std::string("Assembly failed: ") + e.what();
        }
        const bool cancelled = job->cancelled() && !report.ok;
        job->finish();
        return [this, out, combined, cancelled, report = std::move(report)] {
            busy_ = false;
            if (cancelled) return set_status(combined ? "Export cancelled. No file was saved." : "Export cancelled. The folder is not complete: " + out);
            if (!report.ok) return set_status(report.error);
            size_t used = 0;
            std::set<std::string> files;
            for (const auto& p : report.parts) {
                used += p.status == "used";
                if (!p.file.empty()) files.insert(p.file);
            }
            set_status("Saved " + out + " (" + std::to_string(used) + " parts" +
                       (files.empty() ? std::string() : " in " + std::to_string(files.size()) + " files") + ", " +
                       std::to_string(report.joints) + " joints)." + infusion_note(report));
        };
    });
}

// The character as a VRChat avatar (.glb, .fbx via Blender, setup notes) in a folder the
// user picked, with the look on show.
void RipperTool::export_vrchat(const std::wstring& folder) {
    Impl& im = *impl_;
    if (const std::string why = export_blocker(); !why.empty()) return set_status(why);
    const std::string out = wide_to_utf8(folder + L"\\" + file_name() + L" (VRChat)");
    const std::string dat_path = g_app->data_gw2.file_info.file_path;
    ch::CharacterManifest manifest = dressed_manifest();
    const rp::AssemblyOptions opt = assembly_options(true);
    ++im.request;
    set_busy(true);
    set_status("Building the VRChat avatar of " + manifest.name + " (Blender runs in the background)...");
    const ExportJob job = begin_export_job(ExportOwner::Character, "VRChat export: " + manifest.name, true);
    im.worker.run([this, manifest = std::move(manifest), dat_path, out, opt, job]() -> ToolWorker::Done {
        rp::VrchatReport report;
        try {
            rp::VrchatOptions vrc;
            vrc.progress = job.get();
            vrc.cancel = job->cancel_flag();
            report = rp::export_vrchat(manifest, dat_path, out, opt, vrc);
        } catch (const std::exception& e) {
            report.error = std::string("VRChat export failed: ") + e.what();
        }
        const bool cancelled = job->cancelled() && report.fbx.empty();
        job->finish();
        return [this, out, cancelled, report = std::move(report)] {
            busy_ = false;
            if (cancelled) return set_status("Export cancelled. The folder is not complete: " + out);
            if (!report.ok) return set_status(report.error);
            const std::string infusion = infusion_note(report.assembly);
            if (!report.fbx.empty()) set_status("Saved " + report.fbx + " - see the VRChat setup notes beside it." + infusion);
            else set_status("Saved " + report.glb + " - no .fbx: " + report.blender + infusion);
        };
    });
}

void RipperTool::export_unity(HWND owner) {
    Impl& im = *impl_;
    if (const std::string why = export_blocker(); !why.empty()) return set_status(why);
    ++im.request;
    export_unity_avatar(owner, dressed_manifest(), assembly_options(true), g_app->data_gw2.file_info.file_path,
                        [this, life = std::weak_ptr<int>(life_)](bool busy, const std::string& status) {
                            if (life.expired()) return;
                            set_busy(busy);
                            set_status(status);
                        });
}

void RipperTool::build_map() {
    Impl& im = *impl_;
    if (busy_ || !g_app) return;
    const CmapEnsure r = castlemist::cmap::built() ? rebuild_content_map(im.worker.window()) : ensure_content_map(im.worker.window());
    switch (r) {
    case CmapEnsure::Ready:
        set_status("Content map ready.");
        if (im.st.current) fetch_character(im.st.current->manifest.tab_id);
        break;
    case CmapEnsure::Building: set_status("Still building the content map..."); break;
    case CmapEnsure::Started: set_status("Building the content map from the cntc packs... (one-time)"); break;
    case CmapEnsure::InUse: set_status("Wait for the current fetch or preview to finish, then Build map."); break;
    case CmapEnsure::NeedDat: set_status("Open Gw2.dat first (File > Open), then Build map. Current map kept."); break;
    case CmapEnsure::NeedIndex:
        set_status("Open the Gw2.dat index DB first (File > Open Index DB), then Build map. Current map kept.");
        break;
    }
}

// ---- the preview -----------------------------------------------------------------------

void RipperTool::set_preview_weapons(bool on) {
    if (on == preview_weapons_) return;
    preview_weapons_ = on;
    request_preview(true);
}

void RipperTool::request_preview(bool at_once) {
    if (at_once) {
        impl_->worker.kill_timer(kPreviewTimer);
        load_preview();
    } else {
        impl_->worker.set_timer(kPreviewTimer, kPreviewRestMs);
    }
}

void RipperTool::set_hide_covered(bool on) {
    if (on == hide_covered_) return;
    hide_covered_ = on;
    fill_parts();   // the picture is the same; what the file holds is not
    emit(Status | Preview);
}

RipperTool::PartRow RipperTool::part_row(const rp::AssemblyPart& p, bool hide_covered) {
    PartRow row{p.name, p.status, p.reason};
    if (p.covered_by.empty() || hide_covered || p.status == "dropped") return row;
    std::string by;
    for (const std::string& s : p.covered_by) by += (by.empty() ? "" : ", ") + s;
    row.status = "used";
    row.reason = (p.name == "hair" ? "whole hair in the file; the picture hides the strands under the "
                                   : "in the file; the picture hides it under the ") + by;
    return row;
}

void RipperTool::fill_parts() {
    parts_.clear();
    size_t used = 0, covered = 0, left_out = 0;
    for (const rp::AssemblyPart& p : impl_->report.parts) {
        parts_.push_back(part_row(p, hide_covered_));
        // Bare in the picture only since the View page took its piece off: the file has the piece over it.
        // The underwear alone over it means the same: the armor is off.
        const bool bare = p.covered_by.empty() ? p.status == "used" : p.covered_by == std::vector<std::string>{"underwear"};
        const std::string over = bare ? rp::slot_over(p.name) : std::string();
        if (std::find(impl_->taken_off.begin(), impl_->taken_off.end(), over) != impl_->taken_off.end()) {
            parts_.back().status = hide_covered_ ? "hidden" : "used";
            parts_.back().reason = hide_covered_ ? "not in the file: under the " + over : "in the file, under the " + over;
        }
        const bool in_file = parts_.back().status == "used";
        used += in_file;
        left_out += !in_file;
        covered += in_file && !p.covered_by.empty() && !hide_covered_;
    }
    if (!impl_->report.ok) return;
    for (const std::string& slot : impl_->taken_off) {
        parts_.push_back({slot, "used", "in the file; taken off in the picture (View page)"});
        ++used;
    }
    preview_note_ = std::to_string(used) + " parts in the file" +
                    (covered ? " (" + std::to_string(covered) + " covered, not shown here)" : "") + ", " +
                    std::to_string(left_out) + " left out \xC2\xB7 " + std::to_string(impl_->report.joints) + " joints" +
                    (impl_->report_weapons ? "" : " \xC2\xB7 no weapons (as the VRChat avatar)");
    for (const std::string& w : impl_->report.warnings) preview_note_ += " \xC2\xB7 " + w;
}

// The combined character with the options the exports get, always in its in-game look: what armor covers is
// hidden in the picture (part_row says what the file does with it).
void RipperTool::load_preview() {
    Impl& im = *impl_;
    const unsigned gen = ++im.preview_gen;   // whatever is in flight shows an older choice
    if (im.preview_stop) *im.preview_stop = true;
    if (im.photo_stop) *im.photo_stop = true;   // for the look before this one: photo mode asks again
    im.preview_stop = std::make_shared<std::atomic<bool>>(false);
    preview_busy_ = false;
    const auto nothing = [&](const char* why) {
        im.model.reset();
        im.slider_reach.clear();
        im.report = {};
        im.taken_off.clear();
        parts_.clear();
        clips_.clear();
        ++clips_version_;
        pose_ = preview::bind_pose();
        preview_note_ = why;
        if (surface_) surface_->set_model(nullptr);
        emit(Preview);
    };
    if (!im.st.current) return nothing("");
    if (!surface_) return nothing("No preview: the 3D view could not be created.");
    if (!have_dat()) return nothing("Open Gw2.dat first (File > Open) - the models and textures come from it.");
    preview_busy_ = true;
    if (!im.model) preview_note_ = "Composing " + im.st.current->manifest.name + "...";
    emit(Preview);
    std::shared_ptr<MapReader> reader = have_map() ? std::make_shared<MapReader>() : nullptr;
    std::vector<std::string> taken_off;
    for (const ch::ManifestPiece& p : im.st.current->manifest.pieces)
        if (p.status == ch::PieceStatus::Ok && armor_.off().count(p.slot)) taken_off.push_back(p.slot);
    im.worker.post(kPreviewJob, {},
                   [this, gen, taken_off = std::move(taken_off), manifest = preview_manifest(), dat = g_app->data_gw2.file_info.file_path,
                    opt = preview_options(), reader, composer = im.composer, stop = im.preview_stop](Gw2Dat*) mutable -> ToolWorker::Done {
                       opt.cancel = stop.get();
                       auto model = std::make_shared<ModelPreview>();
                       rp::AssemblyReport report;
                       std::map<std::string, float> reach;
                       try {
                           report = composer->compose(manifest, dat, *model, opt);
                           if (report.face_rig) reach = rp::face_slider_reach(*model, *report.face_rig);
                           // The view draws no emissive textures: the glow (colour, intensity) goes onto the
                           // diffuse here, so its slider shows. The exports keep it apart.
                           rp::glow_into_diffuse(*model);
                           fit_model_bounds(*model);   // an assembled model comes without its bounds
                       } catch (const std::exception& e) {
                           report.ok = false;
                           report.error = std::string("Assembly failed: ") + e.what();
                       }
                       reader.reset();
                       return [this, gen, taken_off = std::move(taken_off), model = std::move(model), report = std::move(report),
                               reach = std::move(reach), sliders = std::move(opt.face_sliders),
                               name = std::move(manifest.name)]() mutable {
                           if (gen != impl_->preview_gen) return;   // a newer choice is being composed
                           preview_busy_ = false;
                           ++previews_done_;
                           impl_->report = report;
                           impl_->report_weapons = preview_weapons_;
                           impl_->taken_off = std::move(taken_off);
                           fill_parts();
                           if (!report.ok) {
                               impl_->model.reset();
                               impl_->slider_reach.clear();
                               if (surface_) surface_->set_model(nullptr);
                               preview_note_ = "No preview: " + report.error;
                           } else {
                               impl_->model = std::move(model);
                               if (surface_) surface_->set_model(impl_->model, impl_->model_of == name);
                               impl_->model_of = name;
                               impl_->model_sliders = std::move(sliders);
                               impl_->slider_reach = std::move(reach);
                               impl_->face_rig = impl_->report.face_rig;
                               match_face_sliders();
                               pose_face();   // the sliders may have moved while it was composed
                               fill_clips();
                           }
                           emit(Preview | View | Look);
                       };
                   });
}

PhotoSource RipperTool::photo() {
    PhotoSource src;
    if (!impl_->st.current) return src;
    src.name = impl_->st.current->manifest.name;
    src.view = [this] { return surface_.get(); };
    src.stop_load = [this] {
        if (impl_->photo_stop) *impl_->photo_stop = true;
    };
    src.load = [this](PhotoSource::Loaded done) {
        Impl& im = *impl_;
        if (moves_ == Moves::All && im.model && !preview_busy_) return done(im.model, {});
        if (im.photo_stop) *im.photo_stop = true;
        im.photo_stop = std::make_shared<std::atomic<bool>>(false);
        rp::AssemblyOptions opt = preview_options();
        opt.animations = true;
        opt.clip_prefixes.clear();
        std::shared_ptr<MapReader> reader = have_map() ? std::make_shared<MapReader>() : nullptr;
        im.worker.post(kPhotoJob, {}, [done, opt, reader, manifest = preview_manifest(), dat = g_app->data_gw2.file_info.file_path,
                                       composer = im.composer, stop = im.photo_stop](Gw2Dat*) mutable -> ToolWorker::Done {
            opt.cancel = stop.get();
            auto model = std::make_shared<ModelPreview>();
            std::string error;
            try {
                const rp::AssemblyReport report = composer->compose(manifest, dat, *model, opt);
                if (!report.ok) error = report.error.empty() ? "the character could not be put together" : report.error;
                rp::glow_into_diffuse(*model);
                fit_model_bounds(*model);
            } catch (const std::exception& e) {
                error = e.what();
            }
            reader.reset();
            if (*stop) return nullptr;   // nobody waits for it, or the look has changed since
            return [done, model, error] { done(error.empty() ? model : nullptr, error); };
        });
    };
    return src;
}

// The face-detail sliders on the model on show, without composing it again: its blend shapes
// (rp::add_face_morphs made them, the same ones the exports write) mixed with the weights an
// export of these values gets, off the UI thread. One mix at a time: the values that changed
// meanwhile are mixed next, so a drag shows its newest step and skips what it is too slow for.
void RipperTool::pose_face() {
    Impl& im = *impl_;
    if (!im.model || !im.face_rig || !surface_ || im.posing || look_.sliders == im.model_sliders) return;
    if (!im.st.current || im.st.current->manifest.name != im.model_of) return;   // still the last character's face
    im.posing = true;
    im.worker.run([this, model = im.model, rig = im.face_rig, sliders = look_.sliders]() -> ToolWorker::Done {
        std::vector<ModelSurface::MeshVertices> meshes;
        try {
            for (size_t i = 0; i < model->meshes.size(); ++i) {
                const ModelMeshCPU& mesh = model->meshes[i];
                if (mesh.morphs.empty()) continue;
                const std::vector<float> weights = rp::face_morph_weights(mesh, *rig, sliders);
                meshes.push_back({i, shaped_vertices(mesh, &weights)});
            }
        } catch (const std::bad_alloc&) {   // out of memory: this step is skipped, the next drag tries again
            return [this] { impl_->posing = false; };
        }
        return [this, model, sliders, meshes = std::move(meshes)] {
            Impl& im = *impl_;
            im.posing = false;
            if (model == im.model) {   // else: another character or look was composed meanwhile
                im.model_sliders = sliders;
                surface_->update_vertices(meshes);
                ++faces_posed_;
            }
            pose_face();
        };
    });
}

bool RipperTool::face_busy() const { return impl_->posing; }

// The export's options, with what only the preview shows: the body kept under the armor (UV
// discard), the game's materials for Shader mode, and the race's moves when the View page asks.
rp::AssemblyOptions RipperTool::preview_options() const {
    rp::AssemblyOptions opt = assembly_options(!preview_weapons_);
    opt.hide_covered_body = true;   // the in-game look, whatever the file will hold
    opt.keep_covered_body = true;
    opt.game_materials = true;
    opt.animations = moves_ != Moves::None;
    if (moves_ == Moves::Idle) opt.clip_prefixes = {"ugmidle"};
    return opt;
}

ch::CharacterManifest RipperTool::preview_manifest() const {
    if (!impl_->st.current) return {};
    return preview::without_hidden(dressed_manifest(), armor_);
}

// The armor stays with the outfit apart, so that it is there when the outfit comes off.
ch::WornOutfit RipperTool::preview_outfit() const {
    const std::set<std::string>& off = armor_.off();
    return {off.count("Coat") || dress_->dressed().outfit.empty() ? 0u : outfit(), outfit_helm_shown() && !off.count("Helm")};
}

ch::CharacterManifest RipperTool::dressed_manifest() const {
    return impl_->st.current ? dress_->dressed().manifest : ch::CharacterManifest{};
}

std::vector<std::pair<uint32_t, std::string>> RipperTool::outfits() const {
    std::vector<std::pair<uint32_t, std::string>> out;
    if (!have_map()) return out;
    for (const auto& [id, skins] : castlemist::cmap::outfits())
        out.emplace_back(id, content_name_copy(castlemist::cmap::CONTENT_TYPE_OUTFIT, id).value_or("Outfit " + std::to_string(id)));
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::tie(a.second, a.first) < std::tie(b.second, b.first); });
    return out;
}

std::string RipperTool::outfit_name() const {
    if (!outfit()) return {};
    return content_name_copy(castlemist::cmap::CONTENT_TYPE_OUTFIT, outfit()).value_or("Outfit " + std::to_string(outfit()));
}

void RipperTool::set_outfit(uint32_t id) {
    if (!impl_->st.current) return set_status("Fetch a character first.");
    if (!have_map()) return set_status("Outfits need the content map (Build map).");
    if (id == outfit()) return;
    dress_->set_outfit(id);
    emit(View);
    if (id != outfit()) return set_status(dress_->note());
    set_status(id ? "Wearing the outfit " + outfit_name() + ". The exports wear it too." : "The outfit is off.");
}

void RipperTool::show_outfit_helm(bool on) {
    dress_->set_outfit_helm(on);
    emit(View);
}

// ---- the View page ---------------------------------------------------------------------

void RipperTool::set_armor_shown(int index, bool on) {
    const preview::ArmorToggles before = armor_;
    armor_.set_shown(index, on);
    if (armor_ == before) return;
    emit(View);
    request_preview(false);
}

void RipperTool::set_all_armor(bool on) {
    const preview::ArmorToggles before = armor_;
    armor_.set_all(on);
    if (armor_ == before) return;
    emit(View);
    request_preview(true);
}

void RipperTool::set_light(const preview::Light& light) {
    light_ = light;
    light_.clamp();
    if (surface_) surface_->set_light(light_);
    emit(View);
}

void RipperTool::set_preview_moves(bool on) {
    if (on == preview_moves()) return;
    moves_ = on ? Moves::All : Moves::None;
    want_idle_ = false;
    if (!on) bind_pose();   // an idle or a paused frame is kept while more clips load
    emit(View);
    request_preview(true);
}

// The clips of the model on show, and the pose put back when the same clip is still there.
void RipperTool::fill_clips() {
    const preview::Pose was = pose_;
    const std::string was_name =
        was.clip >= 0 && static_cast<size_t>(was.clip) < clips_.size() ? clips_[static_cast<size_t>(was.clip)].name : "";
    clips_.clear();
    ++clips_version_;
    pose_ = preview::bind_pose();
    if (!surface_) return;
    for (int i = 0; i < surface_->clip_count(); ++i) clips_.push_back(ClipRow{surface_->clip_name(i), surface_->clip_duration(i)});
    if (want_idle_) {
        want_idle_ = false;
        if (!play_idle()) set_status("This race has no idle clip.");
        return;
    }
    if (was_name.empty()) return;
    for (size_t i = 0; i < clips_.size(); ++i)
        if (clips_[i].name == was_name) {
            surface_->play_clip(static_cast<int>(i));
            pose_ = preview::play(static_cast<int>(i));
            if (was.kind == preview::Pose::Kind::Paused) {
                surface_->set_playing(false);
                surface_->seek(was.time);
                pose_ = preview::pause(pose_, was.time);
            }
            return;
        }
}

void RipperTool::play_clip(int row) {
    if (!surface_) return;
    if (row < 0 || row >= static_cast<int>(clips_.size())) return bind_pose();
    surface_->play_clip(row);
    pose_ = preview::play(row);
    emit(View);
}

void RipperTool::bind_pose() {
    want_idle_ = false;
    if (surface_) surface_->play_clip(-1);
    pose_ = preview::bind_pose();
    emit(View);
}

bool RipperTool::play_idle() {
    std::vector<std::string> names;
    for (const ClipRow& c : clips_) names.push_back(c.name);
    const int row = preview::idle_clip(names);
    if (!surface_ || row < 0) return false;
    surface_->play_clip(row);
    pose_ = preview::play(row);
    return true;
}

void RipperTool::idle_pose() {
    if (play_idle()) return emit(View);
    if (moves_ != Moves::None && !preview_busy_) return set_status("This race has no idle clip.");
    want_idle_ = true;
    if (moves_ == Moves::None) {
        moves_ = Moves::Idle;
        request_preview(true);
    }
    emit(View);
}

void RipperTool::toggle_playing() {
    if (!surface_ || pose_.clip < 0) return;
    if (pose_.kind == preview::Pose::Kind::Playing) {
        surface_->set_playing(false);
        pose_ = preview::pause(pose_, surface_->clip_time());
    } else {
        surface_->set_playing(true);
        pose_.kind = preview::Pose::Kind::Playing;
    }
    emit(View);
}

void RipperTool::pause_on_frame(int frame) {
    if (!surface_ || pose_.clip < 0 || static_cast<size_t>(pose_.clip) >= clips_.size()) return;
    const float seconds = clips_[static_cast<size_t>(pose_.clip)].seconds;
    pose_ = preview::pause_on_frame(pose_, frame, seconds);
    surface_->set_playing(false);
    surface_->seek(pose_.time);
    emit(View);
}

int RipperTool::frame_count() const {
    if (pose_.clip < 0 || static_cast<size_t>(pose_.clip) >= clips_.size()) return 1;
    return preview::frame_count(clips_[static_cast<size_t>(pose_.clip)].seconds);
}

int RipperTool::frame() const {
    if (pose_.clip < 0 || static_cast<size_t>(pose_.clip) >= clips_.size()) return 0;
    const float t = pose_.kind == preview::Pose::Kind::Playing && surface_ ? surface_->clip_time() : pose_.time;
    return preview::frame_at(t, clips_[static_cast<size_t>(pose_.clip)].seconds);
}

void RipperTool::open_game11() {
    if (!impl_->st.current) return set_status("Pick a character first.");
    if (!have_dat()) return set_status("Open Gw2.dat first (File > Open).");
    if (const std::string why = dress_->blocker(); !why.empty()) return set_status(why);
    const ch::CharacterManifest worn = preview::without_hidden(dress_->dressed().under, armor_);
    if (on_open_game11) return on_open_game11(worn, assembly_options(!preview_weapons_), preview_outfit());
    const ToolOpeners& o = tool_openers();
    if (!o.char_editor || !o.char_editor_build) return set_status("Game 1:1 needs the browser shell.");
    // Says why when it cannot open.
    if (!open_character_editor(g_app->hwnd_main)) return set_status("Game 1:1 did not open.");
    o.char_editor_build(worn, assembly_options(!preview_weapons_), preview_outfit());
    set_status("Sent " + impl_->st.current->manifest.name + " to Character Creation. That window says when it is built.");
}

// ---- the look --------------------------------------------------------------------------

namespace {

uint32_t& colour_of(ch::CharacterLook& l, int which) {
    switch (which) {
    case 0: return l.skin_color;
    case 1: return l.hair_color;
    case 2: return l.hair_color2;
    case 3: return l.eye_color;
    case 4: return l.pattern_color;
    default: return l.glow_color;
    }
}

const castlemist::cmap::Palette* palette_of(const ch::CharacterManifest& m, int which) {
    if (!have_map()) return nullptr;
    const rp::RacePalettes p = rp::race_palettes(m.race, m.gender);
    const uint32_t uid = which == 0 ? p.skin : which <= 2 ? p.hair : which == 3 ? p.eye : which == 4 ? p.pattern : p.glow;
    return uid ? castlemist::cmap::palette(uid) : nullptr;
}

std::optional<std::array<uint8_t, 3>> swatch_of(const ch::CharacterManifest& m, int which, uint32_t id) {
    if (!id) return std::nullopt;
    if (const castlemist::cmap::Palette* p = palette_of(m, which))
        for (const auto& c : p->colors)
            if (c.id == id) return rp::swatch_rgb(*p, c);
    return std::nullopt;
}

std::string colour_name(int which, uint32_t id) {
    if (!id) return which == 2 ? "same as hair" : which == 5 ? "no glow" : "default";
    const std::string n = rp::color_name(id);
    return n.empty() ? "colour " + std::to_string(id) : n;
}

// Glow swatches are stored dim; show them lit, the way they glow.
std::array<uint8_t, 3> lit(std::array<uint8_t, 3> rgb) {
    const int peak = std::max({rgb[0], rgb[1], rgb[2]});
    if (peak > 0)
        for (uint8_t& v : rgb) v = static_cast<uint8_t>(v * 255 / peak);
    return rgb;
}

// The status line under a tab's pictures.
std::string pick_hint(int tab, bool none) {
    return tab == RipperTool::kBeardTab && none ? std::string("This race has no beard options.")
                                                : std::string("Pick ") + kPick[tab] + ". Colours are beside the pictures.";
}

// Everything that changes how a tab's pictures look.
std::string thumbs_key(const ch::CharacterLook& l, int tab) {
    char k[256];
    std::snprintf(k, sizeof k, "%d|%d|%d|%d|%u|%u|%u|%u|%d|%u|%d", tab, tab == 0 ? -1 : l.face, tab == 1 ? -1 : l.hair,
                  tab == 2 ? -1 : l.ears, l.skin_color, l.hair_color, l.hair_color2, l.eye_color,
                  tab == RipperTool::kPatternTab ? -1 : l.pattern, l.pattern_color,
                  (tab == RipperTool::kBeardTab || tab == RipperTool::kPatternTab) ? -1 : l.beard);
    return k;
}

int& option_of(ch::CharacterLook& l, int tab) {
    switch (tab) {
    case 0: return l.face;
    case 1: return l.hair;
    case 2: return l.ears;
    case RipperTool::kBeardTab: return l.beard;
    default: return l.pattern;
    }
}

} // namespace

const std::vector<rp::ImageRgba>* RipperTool::options() const {
    const auto it = impl_->thumbs.find(shown_key_thumbs_);
    return it == impl_->thumbs.end() ? nullptr : &it->second;
}

bool RipperTool::option_available(int index) const {
    const std::vector<rp::ImageRgba>* shown = options();
    if (index < 0 || !shown || static_cast<size_t>(index) >= shown->size()) return true;
    return !rp::is_missing_thumbnail((*shown)[static_cast<size_t>(index)]);
}

int RipperTool::option() const {
    if (look_tab_ == kFaceDetailsTab) return -1;
    ch::CharacterLook copy = look_;
    return option_of(copy, look_tab_);
}

std::vector<RipperTool::ColourRow> RipperTool::colours() const {
    std::vector<ColourRow> out;
    if (!impl_->st.current) return out;
    const ch::CharacterManifest& m = impl_->st.current->manifest;
    ch::CharacterLook copy = look_;
    for (int i = 0; i < kColours; ++i) {
        ColourRow r;
        const uint32_t id = colour_of(copy, i);
        r.label = kColourNames[i];
        r.name = colour_name(i, id);
        r.usable = palette_of(m, i) != nullptr;
        if (auto c = swatch_of(m, i, id)) {
            r.set = true;
            r.rgb = rgb_of(i == 5 ? lit(*c) : *c);
        }
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<RipperTool::PaletteCell> RipperTool::palette() const {
    std::vector<PaletteCell> out;
    if (palette_target_ < 0 || !impl_->st.current) return out;
    const castlemist::cmap::Palette* p = palette_of(impl_->st.current->manifest, palette_target_);
    if (!p) return out;
    ch::CharacterLook copy = look_;
    const uint32_t chosen = colour_of(copy, palette_target_);
    out.push_back(PaletteCell{0, 0, "Default (as the texture is authored)", chosen == 0});
    for (const auto& c : p->colors) {
        const auto rgb = rp::swatch_rgb(*p, c);
        const std::string n = rp::color_name(c.id);
        out.push_back(PaletteCell{c.id, rgb_of(palette_target_ == 5 ? lit(rgb) : rgb), n.empty() ? "Colour " + std::to_string(c.id) : n,
                                  c.id == chosen});
    }
    return out;
}

std::vector<RipperTool::SliderRow> RipperTool::face_sliders() const {
    std::vector<SliderRow> out;
    if (!impl_->face_rig) return out;
    const std::map<std::string, float>& reach = impl_->slider_reach;
    for (const castlemist::face::Slider& s : impl_->face_rig->set.sliders) {
        const auto it = look_.sliders.find(s.name);
        const auto moves = reach.find(s.name);
        const bool works = moves == reach.end() || moves->second >= kSliderReach;
        out.push_back(SliderRow{s.name, s.group, s.label, it == look_.sliders.end() ? 50 : static_cast<int>(it->second * 100 + 0.5f),
                                works ? "" : "Does nothing on this face"});
    }
    return out;
}

// A look saved with the names of an older Castlemist: the values go to the game's sliders, on
// show and in what counts as saved. The file keeps its own until the look is saved.
void RipperTool::match_face_sliders() {
    std::vector<std::string> unknown;
    look_.sliders = castlemist::face::match_sliders(impl_->face_rig->set, look_.sliders, &unknown);
    saved_look_.sliders = castlemist::face::match_sliders(impl_->face_rig->set, saved_look_.sliders);
    if (unknown.empty()) return;
    std::string names;
    for (const std::string& n : unknown) names += (names.empty() ? "" : ", ") + n;
    set_status("This race has no such face slider in the game, so it is left out: " + names + ".");
}

void RipperTool::reset_face() {
    look_.sliders.clear();
    set_status(std::string("Face details back to the middle.") + (look_dirty() ? " Save look to keep it." : ""));
    emit(Look);
    pose_face();
}

// The game has glow colours for sylvari alone (rp::race_palettes).
std::string RipperTool::glow_note() const {
    if (!impl_->st.current) return {};
    const ch::CharacterManifest& m = impl_->st.current->manifest;
    if (rp::race_palettes(m.race, m.gender).glow == 0) return "Only sylvari glow.";
    if (!have_map()) return "Build map first: the colours come from it.";
    if (look_.glow_color == 0) return "Pick a Glow colour first.";
    return {};
}

int RipperTool::glow_percent() const { return static_cast<int>(look_.glow_intensity * 100 + 0.5f); }

std::vector<std::string> RipperTool::physiques() const {
    std::vector<std::string> out{"Not set"};
    const int n = std::max(physique_count_, look_.physique + 1);
    for (int i = 1; i <= n; ++i) out.push_back("Physique " + std::to_string(i));
    return out;
}

// The look changed: the status says what, the pictures follow when they show it, and the
// preview is composed again once the choices rest.
void RipperTool::look_changed(const std::string& what, bool thumbs) {
    set_status(what + (look_dirty() ? " - Save look to keep it." : ""));
    emit(Look);
    if (thumbs && look_tab_ != kFaceDetailsTab) start_thumbs();
    request_preview(false);
}

void RipperTool::set_look_tab(int tab) {
    if (tab < 0 || tab >= kLookTabs) return;
    look_tab_ = tab;
    palette_target_ = -1;
    if (tab == kFaceDetailsTab) {
        emit(Look | Options | Palette);
        return set_status("Drag a slider to change the face. The export gets the same face.");
    }
    shown_key_thumbs_.clear();
    emit(Look | Options | Palette);
    start_thumbs();
    if (const auto* shown = options()) set_status(pick_hint(tab, shown->empty()));   // already rendered
}

void RipperTool::start_thumbs(bool quiet) {
    Impl& im = *impl_;
    if (!im.st.current) return;
    const std::string key = thumbs_key(look_, look_tab_);
    if (im.thumbs.count(key)) {
        shown_key_thumbs_ = key;
        return emit(Options);
    }
    if (!have_dat()) {
        if (!quiet) set_status("Open Gw2.dat first (File > Open) - the pictures come from it.");
        return;
    }
    if (pending_key_thumbs_ == key) return;
    pending_key_thumbs_ = key;
    const unsigned req = ++im.thumbs_request;
    const int tab = look_tab_;
    const ch::CharacterManifest& m = im.st.current->manifest;
    // Colours resolve here: palettes are read on the UI thread only.
    rp::AssemblyOptions opt;
    if (have_map()) rp::apply_look(opt, look_, m.race, m.gender);
    else {
        opt.face = look_.face, opt.hair = look_.hair, opt.ears = look_.ears;
        opt.beard = look_.beard;
    }
    opt.glow_rgb.reset();
    const auto skin = swatch_of(m, 0, look_.skin_color).value_or(std::array<uint8_t, 3>{190, 160, 120});
    const auto pattern = swatch_of(m, 4, look_.pattern_color).value_or(std::array<uint8_t, 3>{40, 70, 40});
    emit(Options);
    if (!quiet) set_status(std::string("Rendering the ") + kTabNames[tab] + " pictures...");
    im.worker.run([this, req, tab, key, opt, skin, pattern, quiet, manifest = m,
                   dat = g_app->data_gw2.file_info.file_path]() -> ToolWorker::Done {
        std::vector<rp::ImageRgba> images;
        std::string error;
        try {
            if (tab == kPatternTab) images = rp::pattern_thumbnails(manifest, dat, skin, pattern, kThumb * 2, &error);
            else {
                const rp::LookPart part = tab == 0   ? rp::LookPart::Face
                                          : tab == 1 ? rp::LookPart::Hair
                                          : tab == 2 ? rp::LookPart::Ears
                                                     : rp::LookPart::Beard;
                images = rp::look_thumbnails(manifest, dat, part, opt, kThumb, &error);
            }
        } catch (const std::exception& e) {
            error = e.what();
        }
        return [this, req, tab, key, quiet, images = std::move(images), error = std::move(error)]() mutable {
            Impl& im = *impl_;
            if (!im.st.current) return;
            if (key == pending_key_thumbs_) pending_key_thumbs_.clear();
            if (!error.empty() && images.empty()) {
                emit(Options);
                return set_status("Could not render the pictures: " + error);
            }
            const bool none = images.empty();
            im.thumbs[key] = std::move(images);
            if (tab == look_tab_ && key == thumbs_key(look_, look_tab_)) {
                shown_key_thumbs_ = key;
                emit(Options);
                if (!quiet) set_status(pick_hint(tab, none));
            } else if (req == im.thumbs_request) {
                start_thumbs();   // the look changed meanwhile
            }
        };
    });
}

void RipperTool::pick_option(int index) {
    if (!impl_->st.current || look_tab_ == kFaceDetailsTab) return;
    const std::vector<rp::ImageRgba>* shown = options();
    const int count = shown ? static_cast<int>(shown->size()) : 0;
    if (index >= count || index < (options_have_none() ? -1 : 0)) return;
    if (!option_available(index))
        return set_status(std::string(kTabNames[look_tab_]) + " " + std::to_string(index + 1) +
                          " has no model in this Gw2.dat. Pick another one.");
    option_of(look_, look_tab_) = index;
    emit(Options);
    look_changed(index < 0 ? (look_tab_ == kBeardTab ? "No beard" : "No pattern")
                           : std::string(kTabNames[look_tab_]) + " " + std::to_string(index + 1),
                 false);
}

void RipperTool::open_palette(int which) {
    if (!impl_->st.current || which < 0 || which >= kColours) return;
    if (palette_target_ == which) {
        palette_target_ = -1;
        return emit(Palette);
    }
    if (!palette_of(impl_->st.current->manifest, which))
        return set_status("The colours come from the content map - Build map first.");
    palette_target_ = which;
    emit(Palette);
}

void RipperTool::pick_colour(int cell) {
    const std::vector<PaletteCell> cells = palette();
    if (cell < 0 || static_cast<size_t>(cell) >= cells.size()) return;
    const int which = palette_target_;
    colour_of(look_, which) = cells[static_cast<size_t>(cell)].id;
    palette_target_ = -1;
    emit(Palette);
    // The pictures show the new colour (not the glow).
    look_changed(std::string(kColourNames[which]) + ": " + colour_name(which, colour_of(look_, which)), which != 5);
}

void RipperTool::set_glow(int percent) {
    look_.glow_intensity = static_cast<float>(std::clamp(percent, 0, 100)) / 100.0f;
    look_changed("Glow intensity " + std::to_string(glow_percent()) + "%", false);
}

void RipperTool::set_physique(int index) {
    // Item 0 = not set (the models as they come), then Physique 1..N.
    if (index < 0 || index > std::max(physique_count_, look_.physique + 1)) return;
    look_.physique = index - 1;
    look_changed(index == 0 ? "Physique not set" : "Physique " + std::to_string(index), false);
}

void RipperTool::set_face_slider(int index, int percent, bool final) {
    if (!impl_->face_rig || index < 0 || static_cast<size_t>(index) >= impl_->face_rig->set.sliders.size()) return;
    const std::string& name = impl_->face_rig->set.sliders[static_cast<size_t>(index)].name;
    percent = std::clamp(percent, 0, 100);
    const bool dirty = look_dirty();
    if (percent == 50) look_.sliders.erase(name);   // the middle is what no value means
    else look_.sliders[name] = static_cast<float>(percent) / 100.0f;
    // Not look_changed: the face is posed again, the character is not composed again.
    set_status(name + ": " + std::to_string(percent) + "% (50 = middle)" +
               (look_dirty() ? " - Save look to keep it." : ""));
    if (final || dirty != look_dirty()) emit(Look);
    pose_face();
}

void RipperTool::save_look() {
    if (!impl_->st.current) return set_status("Fetch a character first.");
    const std::string name = impl_->st.current->manifest.name;
    std::string err;
    ch::LookStore store;   // re-read so looks saved elsewhere (CLI) survive
    if (!store.load(ch::default_look_file(), &err)) return set_status(err);
    store.set(name, look_);
    if (!store.save(ch::default_look_file(), &err)) return set_status(err);
    saved_look_ = look_;
    emit(Look);
    set_status("Saved the look of " + name + " - the exports and the preview use the look on show.");
}

} // namespace castlemist::ui::shell
