/// @file
/// @brief Opening a homestead layout (detail/homestead_open.h).

#include "detail/homestead_open.h"

#include "detail/app_state.h"
#include "detail/map_window.h"
#include "detail/popup_host.h"
#include "detail/tool_worker.h"

#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_windows.h"

#include <commdlg.h>
#include <ole2.h>
#include <shellapi.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <optional>

namespace castlemist::ui {
namespace {

using castlemist::world::HomesteadPlan;

constexpr int kJob = 1;   // a newer layout replaces one still queued

std::unique_ptr<ToolWorker> g_worker;
uint64_t g_ask = 0;                            // the layout being opened; a newer one drops the older
std::shared_ptr<HomesteadPlan> g_needs_map;    // read, waiting for the content map
std::optional<HomesteadForWindow> g_waiting;   // for the next window
std::wstring g_last;                           // the layout file opened last

/// Tells the user: in the Map Window when it is open, else in the main window (a refusal in a box).
void say(const std::wstring& text, bool refused) {
    if (mapwin_say_homestead(text, refused ? 20 : 0)) return;
    if (refused) popup_notice(g_app ? g_app->hwnd_main : nullptr, text, L"Decoration layout", MB_ICONINFORMATION);
    else if (g_app && g_app->hwnd_status_label) SetWindowTextW(g_app->hwnd_status_label, text.c_str());
}
void refuse(const std::wstring& why) {
    if (!mapwin_is_open() && g_app && g_app->hwnd_status_label) SetWindowTextW(g_app->hwnd_status_label, L"");
    say(why, true);
}

void show(std::shared_ptr<HomesteadPlan> plan, std::shared_ptr<const HomesteadStandLooks> stands) {
    MapWinParts p;
    const uint32_t open = mapwin_parts(p) ? p.mapFileId : 0;
    const bool same = open && plan->mapFileId && shell::base_of_file_id(open) == shell::base_of_file_id(plan->mapFileId);
    const HomesteadTarget t = homestead_target(*plan, open, same);
    if (!t.mapFileId) return refuse(t.text);
    if (g_app && !open) SetWindowTextW(g_app->hwnd_status_label, L"");
    g_waiting = HomesteadForWindow{std::move(plan), std::move(stands), t.mapFileId, archive_generation(), t.text};
    if (t.mapFileId == open) mapwin_keep_look(false);   // the same map again: its switches stay
    open_map_window_at(g_app ? g_app->hwnd_main : nullptr, t.mapFileId);
}

/// The content map is in memory: finds the map and the models, on the worker.
void resolve(std::shared_ptr<HomesteadPlan> plan) {
    acquire_content_map_reader();
    std::shared_ptr<void> reader(nullptr, [](void*) { release_content_map_reader(); });   // also when the job never runs
    const uint64_t ask = g_ask, archive = archive_generation();
    // Opened for the job alone: the worker would keep the tables after the last window let go of them.
    g_worker->post(kJob, {},
                   [plan = std::move(plan), reader = std::move(reader), ask, archive,
                    path = g_app->data_gw2.file_info.file_path](Gw2Dat*) mutable -> ToolWorker::Done {
                       std::wstring why;
                       std::shared_ptr<const HomesteadStandLooks> stands;
                       try {
                           auto dat = std::make_unique<Gw2Dat>();
                           load_dat_file(*dat, path);
                           castlemist::world::resolve_homestead(*dat, *plan);
                           stands = find_stand_looks(*dat, *plan);
                       } catch (const std::exception&) {
                           why = L"The game's files could not be read.";
                       }
                       reader.reset();
                       return [plan = std::move(plan), stands = std::move(stands), why, ask, archive] {
                           if (ask != g_ask) return;
                           if (archive != archive_generation()) return refuse(L"Another game file was opened meanwhile. Open the layout again.");
                           if (!why.empty()) return refuse(why);
                           show(plan, stands);
                       };
                   });
}

void look_up(std::shared_ptr<HomesteadPlan> plan) {
    switch (ensure_content_map(g_worker->window())) {
    case CmapEnsure::Ready:
        resolve(std::move(plan));
        return;
    case CmapEnsure::Started:
    case CmapEnsure::Building:
        g_needs_map = std::move(plan);
        say(L"Reading the game's list of decorations. The layout opens when that is done.", false);
        return;
    case CmapEnsure::NeedDat:
        return refuse(L"Open the game's Gw2.dat first, then the layout.");
    case CmapEnsure::NeedIndex:
        return refuse(L"A layout needs the file list to find its decorations. Make it with " + castlemist::ui::shell::menu_place_w("tools.setup") + L", then open the layout again.");
    default:
        return refuse(L"The game's list of decorations is in use. Try again in a moment.");
    }
}

ToolWorker& worker() {
    if (!g_worker) {
        g_worker = std::make_unique<ToolWorker>();
        g_worker->on_content_map = [] {
            if (!g_needs_map) return;
            auto plan = std::move(g_needs_map);
            g_needs_map = nullptr;
            // Built, or the build failed: asked again it would start over, so that is the end.
            if (content_map_usable()) resolve(std::move(plan));
            else refuse(L"The game's list of decorations could not be read. See " + castlemist::ui::shell::menu_place_w("tools.data-status") + L".");
        };
    }
    return *g_worker;
}

/// @p f on a later turn of the message loop: not inside a button's click, a drag or a window
/// about to be destroyed.
void later(std::function<void()> f) {
    worker().run([f = std::move(f)]() -> ToolWorker::Done { return f; });
}

} // namespace

std::shared_ptr<const HomesteadStandLooks> find_stand_looks(Gw2Dat& dat, const HomesteadPlan& plan) {
    if (plan.stands.empty()) return nullptr;
    const std::optional<castlemist::composite::Composite> comp = castlemist::ripper::load_composite(dat);
    const auto sliders = castlemist::ripper::face_slider_sets(dat);
    castlemist::armor::StandSource source;
    source.comp = comp ? &*comp : nullptr;
    source.sliders = sliders.get();
    source.skins = castlemist::armor::dress_source(source.comp, [](uint32_t type, uint32_t id) {
        return content_name_copy(type, id).value_or(std::string());
    });
    auto out = std::make_shared<HomesteadStandLooks>();
    for (const castlemist::world::HomesteadStand& s : plan.stands) {
        out->push_back(castlemist::armor::find_stand(s.payload, source));
        out->back().display = s.model;
    }
    return out;
}

std::string stand_text(const castlemist::armor::StandLook& look) {
    std::string s;
    for (const auto& [label, what] : look.lines) s += (s.empty() ? "" : "\n") + label + ": " + what;
    for (const std::string& n : look.notes) s += (s.empty() ? "" : "\n") + n;
    return s;
}

std::string payload_text(const castlemist::world::HomesteadProp& prop) {
    const castlemist::look::StandPayload p =
        castlemist::look::read_stand_payload(prop.payloadType, prop.payloadVersion, prop.payload);
    switch (p.kind) {
    case castlemist::look::StandKind::Text: return "It says: " + prop.payload;
    case castlemist::look::StandKind::Unknown: return p.problem;
    case castlemist::look::StandKind::Armor:
    case castlemist::look::StandKind::Weapon:
        return p.shows() ? "Not shown: this layout has too many different figures and weapons." : "Nothing is on it.";
    default: return prop.payloadType > 1 ? "Nothing is on it." : "";
    }
}

HomesteadTarget homestead_target(const HomesteadPlan& plan, uint32_t open, bool same) {
    std::wstring name = utf8_to_wide(plan.layout.mapName);
    if (name.size() > 80) name.resize(80);
    if (name.empty()) name = L"map " + std::to_wstring(plan.layout.mapId);
    if (plan.layout.mapId == 0) {
        if (open) return {open, L"The file does not say which map it is for. It is shown on the open map."};
        return {0, L"The file does not say which map it is for. Open its map in the Map Window first, then open the layout there."};
    }
    if (plan.mapFileId == 0) return {0, L"This layout is for " + name + L". Your game files do not have that map."};
    if (same) return {open, {}};
    return {plan.mapFileId, open ? L"This layout is for " + name + L", so that map was opened." : L""};
}

void open_homestead_layout(const std::wstring& path) {
    if (!g_app || !g_app->dat_loaded) return refuse(L"Open the game's Gw2.dat first, then the layout.");
    worker();
    g_last = path;
    const uint64_t ask = ++g_ask;
    g_needs_map.reset();
    say(L"Reading the layout\u2026", false);
    g_worker->post(kJob, {}, [path, ask](Gw2Dat*) -> ToolWorker::Done {
        auto plan = std::make_shared<HomesteadPlan>();
        std::string why;
        try {
            if (!castlemist::world::read_homestead_plan(path, *plan, why)) plan.reset();
        } catch (const std::exception&) {
            plan.reset();
            why = "The layout file could not be read.";
        }
        return [plan, why, ask] {
            if (ask != g_ask) return;
            if (!plan) return refuse(utf8_to_wide(why));
            if (plan->layout.props.empty())
                return refuse(utf8_to_wide(castlemist::world::homestead_summary(
                    castlemist::world::homestead_report(plan->layout, [](uint32_t) { return 0u; }))));
            look_up(plan);
        };
    });
}

bool open_homestead_again() {
    if (g_last.empty()) return false;
    open_homestead_layout(std::wstring(g_last));
    return true;
}

void ask_homestead_layout(HWND owner) {
    if (!g_app || !g_app->dat_loaded) return refuse(L"Open the game's Gw2.dat first, then the layout.");
    later([owner] {
        wchar_t path[2048] = L"";
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = IsWindow(owner) ? GetAncestor(owner, GA_ROOT) : nullptr;
        ofn.lpstrTitle = L"Open a homestead or guild hall layout";
        ofn.lpstrFilter = L"Decoration layout (*.xml)\0*.xml\0All files\0*.*\0";
        ofn.lpstrFile = path;
        ofn.nMaxFile = 2048;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        if (GetOpenFileNameW(&ofn)) open_homestead_layout(path);
    });
}

void remove_homestead_layout() {
    ++g_ask;   // one still being read is not wanted either
    g_needs_map.reset();
    later([] {
        MapWinParts p;
        if (!mapwin_parts(p) || !mapwin_homestead()) return;
        g_waiting = HomesteadForWindow{nullptr, nullptr, p.mapFileId, archive_generation(), {}};
        mapwin_keep_look(true);
        open_map_window_at(g_app ? g_app->hwnd_main : nullptr, p.mapFileId);
    });
}

HomesteadForWindow take_homestead(uint32_t mapFileId) {
    std::optional<HomesteadForWindow> w = std::move(g_waiting);
    g_waiting.reset();
    if (!w || w->mapFileId != mapFileId || w->archive != archive_generation()) return {};
    return std::move(*w);
}

void forget_homestead() {
    g_waiting.reset();
    g_needs_map.reset();
    ++g_ask;
}

std::shared_ptr<const HomesteadPlan> homestead_on_map(uint32_t mapFileId) {
    MapWinParts p;
    if (!mapwin_parts(p) || shell::base_of_file_id(p.mapFileId) != shell::base_of_file_id(mapFileId)) return nullptr;
    return mapwin_homestead();
}

void stop_homestead() {
    forget_homestead();
    g_worker.reset();
}

void open_dropped_layout(const std::vector<std::wstring>& files) {
    std::wstring xml;
    for (const std::wstring& f : files) {
        std::wstring ext = std::filesystem::path(f).extension().wstring();
        for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
        if (ext != L".xml") continue;
        if (!xml.empty()) return refuse(L"Drop one layout at a time.");
        xml = f;
    }
    if (xml.empty()) return refuse(L"Only homestead and guild hall layouts (.xml files) can be dropped here.");
    open_homestead_layout(xml);
}

// ------------------------------------------------------------ dropped files --

namespace {

class FileDrop final : public IDropTarget {
public:
    explicit FileDrop(std::function<void(const std::vector<std::wstring>&)> f) : dropped_(std::move(f)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        if (id == IID_IUnknown || id == IID_IDropTarget) {
            *out = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    ULONG STDMETHODCALLTYPE Release() override {
        const LONG n = InterlockedDecrement(&refs_);
        if (n == 0) delete this;
        return static_cast<ULONG>(n);
    }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        FORMATETC f = format();
        files_ = data && data->QueryGetData(&f) == S_OK;
        return answer(effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override { return answer(effect); }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        files_ = false;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        answer(effect);
        FORMATETC f = format();
        STGMEDIUM m{};
        if (!data || data->GetData(&f, &m) != S_OK) return S_OK;
        std::vector<std::wstring> paths;
        const HDROP drop = static_cast<HDROP>(m.hGlobal);
        const UINT n = std::min(DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0), 100u);
        for (UINT i = 0; i < n; ++i) {
            std::wstring p(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
            p.resize(DragQueryFileW(drop, i, p.data(), static_cast<UINT>(p.size())));
            paths.push_back(std::move(p));
        }
        ReleaseStgMedium(&m);
        // The program the files come from waits for this call: the work is for later.
        if (!paths.empty()) later([f = dropped_, paths = std::move(paths)] { f(paths); });
        return S_OK;
    }

private:
    ~FileDrop() = default;
    static FORMATETC format() { return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; }
    HRESULT answer(DWORD* effect) const {
        if (effect) *effect = files_ && (*effect & DROPEFFECT_COPY) ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    std::function<void(const std::vector<std::wstring>&)> dropped_;
    bool files_ = false;
    LONG refs_ = 1;
};

} // namespace

IDropTarget* make_file_drop(std::function<void(const std::vector<std::wstring>&)> dropped) {
    return new FileDrop(std::move(dropped));
}

void accept_file_drops(HWND wnd, std::function<void(const std::vector<std::wstring>&)> dropped) {
    if (!wnd) return;
    OleInitialize(nullptr);   // for the program's life; a thread that has it already says so
    RevokeDragDrop(wnd);
    IDropTarget* target = make_file_drop(std::move(dropped));
    RegisterDragDrop(wnd, target);
    target->Release();   // the window holds it now
}

void refuse_file_drops(HWND wnd) {
    if (wnd) RevokeDragDrop(wnd);
}

} // namespace castlemist::ui
