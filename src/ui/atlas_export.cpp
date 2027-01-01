/// @file
/// @brief The baked UV atlas export (detail/atlas_export.h).
///
/// For materials whose own UVs are a trim sheet (tiled far outside [0,1], reused across many
/// parts of the mesh), "Export glTF (Model)"'s plain textures are right in castlemist's own
/// preview but give a tool that wants one self-contained, non-tiling texture per material
/// (Blender's principled shader, then a Unity/VRChat material) nothing it can use directly. This
/// makes a new, non-overlapping UV layout per material and bakes the real GW2-shaded look into
/// it: see bake_model_atlas()'s own doc comment.

#include "detail/atlas_export.h"

#include "detail/app_state.h"

#include "castlemist/core/long_path.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/vrchat.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace castlemist::ui {
namespace {

namespace bv = castlemist::gw2bgfxview;
namespace eg = castlemist::exportgltf;
namespace fs = std::filesystem;
using castlemist::core::long_path;

const wchar_t* const kClass = L"Gw2ToolAtlasExportWnd";
constexpr UINT_PTR kTimer = 1;
constexpr auto kSlice = std::chrono::milliseconds(25);   // of drawing, then the window's messages

/// What the worker hands to the window's thread.
struct Mailbox {
    struct Piece {
        const std::function<void()>* fn;
        bool over = false, ran = false;
        std::exception_ptr error;
    };
    std::mutex m;
    std::condition_variable cv;
    std::deque<Piece*> pieces;
    std::optional<AtlasExportResult> result;
    bool closed = false;

    /// Worker side: true when @p fn has run on the window's thread, false when it never will.
    bool run(const std::function<void()>& fn) {
        Piece p{&fn};
        std::unique_lock<std::mutex> lock(m);
        if (closed) return false;
        pieces.push_back(&p);
        cv.wait(lock, [&] { return p.over; });
        if (p.error) std::rethrow_exception(p.error);
        return p.ran;
    }
    void close() {
        std::lock_guard<std::mutex> lock(m);
        closed = true;
        for (Piece* p : pieces) p->over = true;
        pieces.clear();
        cv.notify_all();
    }
};

/// The job as the window's thread sees it.
struct Running {
    HWND hwnd = nullptr;
    bv::View* view = nullptr;
    ExportJob job;
    std::shared_ptr<Mailbox> box = std::make_shared<Mailbox>();
    std::function<void(const AtlasExportResult&)> done;
    ~Running() {
        box->close();
        bv::destroy_view(view);   // the swap chain goes before its window
        if (hwnd) DestroyWindow(hwnd);
    }
};
std::unique_ptr<Running> g_run;          // UI thread only
std::atomic<bool> g_worker{false};       // its thread is alive
std::mutex g_stage_mutex;
fs::path g_stage;                        // the folder of its unfinished files, while there is one

struct Waiting {
    AtlasExportIn in;
    std::function<void(const AtlasExportResult&)> done;
};
std::deque<Waiting> g_waiting;           // UI thread only
UINT_PTR g_waiting_timer = 0;            // looks after them, while there are any

void tick() {
    if (!g_run) return;
    const std::shared_ptr<Mailbox> box = g_run->box;
    const auto until = std::chrono::steady_clock::now() + kSlice;
    // A graphics device that is gone answers nothing: check_lost_views() stops the export.
    while (!bv::device_lost()) {
        Mailbox::Piece* piece = nullptr;
        {
            std::lock_guard<std::mutex> lock(box->m);
            if (!box->pieces.empty()) {
                piece = box->pieces.front();
                box->pieces.pop_front();
            }
        }
        if (!piece) break;
        std::exception_ptr error;
        try {
            bv::ViewScope scope(g_run->view);
            (*piece->fn)();
        } catch (...) {
            error = std::current_exception();
        }
        std::lock_guard<std::mutex> lock(box->m);
        if (bv::device_lost()) {   // in the middle of it: what it drew is not to be used
            box->pieces.push_front(piece);
            break;
        }
        piece->error = error;
        piece->ran = piece->over = true;
        box->cv.notify_all();
        if (std::chrono::steady_clock::now() >= until) break;
    }

    std::optional<AtlasExportResult> result;
    {
        std::lock_guard<std::mutex> lock(box->m);
        result = std::exchange(box->result, std::nullopt);
    }
    if (!result) return;
    const auto done = std::move(g_run->done);
    g_run.reset();   // first: done may show a message, and another export may start
    if (done) done(*result);
}

LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_TIMER && wparam == kTimer) {
        tick();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

/// The hidden window and its view, which looks as the main one does.
void open_view(Running& run, HWND main_view) {
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.lpszClassName = kClass;
        registered = RegisterClassExW(&wc) != 0;
    }
    run.hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kClass, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr,
                               inst, nullptr);
    if (!run.hwnd || !main_view || !bv::available()) return;
    {
        bv::ViewScope main(nullptr);
        if (!bv::initialize(main_view)) return;
    }
    std::string error;
    run.view = bv::create_view(run.hwnd, error);
    if (!run.view) return;
    bv::ViewScope scope(run.view);
    bv::copy_main_look();
}

/// Loads the model into the job's view and bakes. False: nothing was baked.
bool bake(const AtlasExportIn& in, Mailbox& box) {
    const std::atomic<bool>* cancel = in.job->cancel_flag();
    auto dat = std::make_unique<Gw2Dat>();
    load_dat_file(*dat, in.dat_path);
    if (*cancel) return false;
    const std::shared_ptr<bv::DecodedTextures> decoded = bv::decode_model_textures(*dat, in.row, cancel, in.material_set);
    if (*cancel) return false;
    bool loaded = false, here = false;
    try {
        for (bool more = decoded != nullptr; more && !*cancel;)
            if (!box.run([&] { more = bv::upload_decoded(*decoded); })) return false;
        here = box.run([&] {
            std::string error;
            loaded = !*cancel && bv::set_model(*dat, in.row, error, decoded.get(), in.material_set);
            if (decoded) bv::drop_decoded(*decoded);
            if (loaded && in.turn) bv::set_view_turn(*in.turn);
        });
    } catch (...) {
        if (decoded) box.run([&] { bv::drop_decoded(*decoded); });
        throw;
    }
    dat.reset();
    if (!here || !loaded) return false;

    in.job->next("Baking the textures");
    bv::BakeHost host;
    host.on_window = [&box](const std::function<void()>& fn) { return box.run(fn); };
    host.progress = [&in](size_t done, size_t total) { in.job->count(done, total, "materials"); };
    host.cancel = cancel;
    return bv::bake_model_atlas(*in.model, in.resolution, &in.materials,
                                in.game_light ? bv::BakeLight::Game : bv::BakeLight::None, host);
}

/// What to say of the chosen materials that kept their own textures (a bake names its texture so).
std::string missed_note(const AtlasExportIn& in, bool baked) {
    const ModelPreview& model = *in.model;
    size_t chosen = 0, missed = 0;
    std::set<uint32_t> drawn;
    for (const ModelMeshCPU& mesh : model.meshes)
        if (!mesh.indices.empty()) drawn.insert(mesh.materialIndex);
    for (size_t i = 0; i < model.materials.size(); ++i) {
        const ModelMaterialCPU& mat = model.materials[i];
        if (!in.materials.count(mat.index) || !drawn.count(static_cast<uint32_t>(i))) continue;
        if (mat.surfaceTex >= 0 && !mat.isEffect) continue;   // glass: left out on purpose, it has its own picture
        ++chosen;
        missed += mat.diffuseTex < 0 || mat.diffuseTex >= static_cast<int>(model.textures.size()) ||
                  model.textures[static_cast<size_t>(mat.diffuseTex)].fileId != (0x80000000u | mat.index);
    }
    if (chosen > 0 && !baked)
        return "The textures could not be baked. The file was saved without baked textures: "
               "it has the model's own textures instead.";
    if (missed > 0)
        return std::to_string(missed) + " of " + std::to_string(chosen) +
               " chosen materials could not be baked. They keep their own textures.";
    return {};
}

/// A folder beside the .glb for the files until they are whole. Gone with this.
struct Staging {
    fs::path dir;
    explicit Staging(const fs::path& glb) {
        const fs::path parent = glb.parent_path();
        const std::wstring base = L".castlemist-atlas-" + std::to_wstring(GetCurrentProcessId());
        std::error_code ec;
        for (int n = 0; n < 100; ++n) {   // never a folder that was there
            const fs::path d = parent / (base + L"-" + std::to_wstring(n));
            if (fs::create_directory(long_path(d), ec)) {
                dir = d;
                std::lock_guard<std::mutex> lock(g_stage_mutex);
                g_stage = d;
                return;
            }
        }
    }
    ~Staging() {
        std::error_code ec;
        if (!dir.empty()) fs::remove_all(long_path(dir), ec);
        std::lock_guard<std::mutex> lock(g_stage_mutex);
        g_stage.clear();
    }
};

/// Writes the .glb and the files beside it: all of them, or none when cancelled.
void save(const AtlasExportIn& in, AtlasExportResult& r) {
    const fs::path glb(in.path);
    const Staging stage(glb);
    if (stage.dir.empty()) {
        r.gltf.error = "Could not write to the folder of '" + wide_to_utf8(in.path) + "'.";
        return;
    }
    eg::GltfExportOptions opts;
    opts.modelFileId = in.file_id;
    opts.writeTextureLog = true;
    opts.cancel = in.job->cancel_flag();
    opts.unmirror = true;
    r.gltf = eg::export_model_gltf(*in.model, wide_to_utf8((stage.dir / glb.filename()).wstring()), opts);
    if (in.job->cancelled()) r.gltf.ok = false;   // nothing leaves the staging folder
    if (!r.gltf.ok) return;
    // The model last: where it is new, the files beside it are too.
    for (std::string* file : {&r.gltf.particlesJsonPath, &r.gltf.textureLogPath, &r.gltf.glbPath}) {
        if (file->empty()) continue;
        const fs::path from(utf8_to_wide(*file)), to = glb.parent_path() / from.filename();
        if (!MoveFileExW(long_path(from).c_str(), long_path(to).c_str(), MOVEFILE_REPLACE_EXISTING)) {
            r.gltf.ok = false;
            r.gltf.error = "Could not write '" + wide_to_utf8(to.wstring()) + "'. Is it open in another program?";
            return;
        }
        *file = wide_to_utf8(to.wstring());
    }
    r.humanoid_note = castlemist::ripper::write_model_humanoid_manifest(*in.model, r.gltf.glbPath).note;
}

AtlasExportResult work(const AtlasExportIn& in, Mailbox& box, bool have_view) {
    AtlasExportResult r;
    try {
        in.job->plan(3);
        in.job->next("Reading the model");
        bool baked = false;
        if (have_view) {
            try {
                baked = bake(in, box);
            } catch (const std::exception&) {
                // Said by the note: the model's own textures are saved.
            }
        }
        if (!in.job->cancelled()) {
            r.note = missed_note(in, baked);
            in.job->last("Saving the model and its textures");
            save(in, r);
        }
    } catch (const std::exception& e) {
        r.gltf.ok = false;
        r.gltf.error = e.what();
    }
    // Clicked too late, the files are whole and stay.
    r.cancelled = !r.gltf.ok && in.job->cancelled();
    return r;
}

/// False: Windows has no window, timer or thread for it.
bool start(AtlasExportIn in, const std::function<void(const AtlasExportResult&)>& done) {
    auto run = std::make_unique<Running>();
    run->job = in.job;
    run->done = done;
    open_view(*run, in.main_view);
    if (!run->hwnd || !SetTimer(run->hwnd, kTimer, USER_TIMER_MINIMUM, nullptr)) return false;
    g_worker = true;
    const bool have_view = run->view != nullptr;
    auto worker = [in = std::move(in), box = run->box, have_view]() mutable {
        {
            AtlasExportResult r = work(in, *box, have_view);
            in.job->finish();
            in = {};
            std::lock_guard<std::mutex> lock(box->m);
            box->result = std::move(r);
        }
        box.reset();
        g_worker = false;   // the last thing it does (wait_atlas_export)
    };
    try {
        std::thread(std::move(worker)).detach();
    } catch (const std::system_error&) {   // Windows is short of memory
        g_worker = false;
        return false;
    }
    g_run = std::move(run);
    return true;
}

/// Starts the next one that waits, once it can.
void look_after_waiting() {
    for (size_t i = 0; i < g_waiting.size();) {   // cancelled while it waited
        if (!g_waiting[i].in.job->cancelled()) {
            ++i;
            continue;
        }
        const Waiting gone = std::move(g_waiting[i]);
        g_waiting.erase(g_waiting.begin() + static_cast<std::ptrdiff_t>(i));
        gone.in.job->finish();
        AtlasExportResult r;
        r.cancelled = true;
        if (gone.done) gone.done(r);
        i = 0;   // done may have run messages
    }
    if (!g_waiting.empty() && !atlas_export_running() && !bv::device_lost()) {
        Waiting next = std::move(g_waiting.front());
        g_waiting.pop_front();
        const ExportJob job = next.in.job;
        if (!start(std::move(next.in), next.done)) {
            job->finish();
            AtlasExportResult r;
            r.gltf.error = "The atlas export could not start. Close other programs to free memory, then try again.";
            if (next.done) next.done(r);
        }
    }
    if (g_waiting.empty() && g_waiting_timer) KillTimer(nullptr, std::exchange(g_waiting_timer, 0));
}

} // namespace

bool atlas_export_running() { return g_run != nullptr || g_worker; }

void begin_atlas_export(AtlasExportIn in, std::function<void(const AtlasExportResult&)> done) {
    if (atlas_export_running() || !g_waiting.empty()) in.job->next("Waiting for the export before it");
    g_waiting.push_back({std::move(in), std::move(done)});
    if (!g_waiting_timer) g_waiting_timer = SetTimer(nullptr, 0, 50, [](HWND, UINT, UINT_PTR, DWORD) { look_after_waiting(); });
    look_after_waiting();
}

bool stop_atlas_export() {
    const bool any = g_run || !g_waiting.empty();
    for (const Waiting& w : std::exchange(g_waiting, {})) {
        w.in.job->cancel();
        w.in.job->finish();
    }
    if (g_waiting_timer) KillTimer(nullptr, std::exchange(g_waiting_timer, 0));
    if (g_run) {
        g_run->job->cancel();
        g_run.reset();
    }
    return any;
}

bool wait_atlas_export(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (g_worker) {
        if (std::chrono::steady_clock::now() >= until) {
            // The process ends under it: what it has written so far goes now.
            std::lock_guard<std::mutex> lock(g_stage_mutex);
            std::error_code ec;
            if (!g_stage.empty()) fs::remove_all(long_path(g_stage), ec);
            return false;
        }
        Sleep(10);
    }
    return true;
}

} // namespace castlemist::ui
