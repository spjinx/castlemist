/// @file
/// @brief Applying an extracted entry to the preview surfaces.

#include "detail/posted_result.h"
#include "detail/app_state.h"
#include "detail/decoration_list.h"
#include "detail/latest_job.h"
#include "detail/name_guess_worker.h"
#include "detail/struct_reader.h"

#include "castlemist/world/load_world.h"

#include "castlemist/core/text.h"
#include "castlemist/extract/audio_view.h"

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <cstdio>
#include <mutex>

#include "castlemist/format/strs_keys.h"
#include "castlemist/format/strs_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui {

void update_preview_texture() {
    if (!g_app->current_entry().is_image || g_app->current_entry().preview_pixels.empty()) {
        castlemist::gfx::clear_texture();
        return;
    }
    // In the browser shell its own image viewer (kind 20) draws every image it
    // decodes, on its worker: a Direct3D copy would be a second, unseen upload.
    if (g_app->embedded && castlemist::ui::shell::image_entry_decodable()) {
        castlemist::gfx::clear_texture();
        return;
    }

    castlemist::gfx::set_texture(g_app->current_entry().preview_dxgi_format, g_app->current_entry().preview_width,
                         g_app->current_entry().preview_height, g_app->current_entry().preview_pitch,
                         g_app->current_entry().preview_pixels.data(), g_app->current_entry().preview_pixels.size());
    g_app->preview_zoom = 1.0f;
    g_app->preview_pan_x = 0.0f;
    g_app->preview_pan_y = 0.0f;
    g_app->preview_rotation_quarters = 0;
}

// Fills the "Chunk:" combo from the CURRENT entry's own already-parsed tree
// (g_app->struct_root, set at the end of populate_struct_tree() below) --
// i.e. exactly the chunks this specific packfile actually contains, not the
// full universe of container fourccs the loaded template knows about. Each
// row is one of root's immediate children as BinaryParser::parseGw2Packfile
// built them: the "Header" node, then one "FOURCC  (vNN)" node per real
// chunk, in file order, with a combo-box index -> ParsedNode::offset mapping
// stashed via CB_SETITEMDATA so on_struct_container_changed() can hand that
// offset straight to struct_tree::select_chunk_by_offset() with no re-parse
// and no string round-trip. Item 0 is always "(select a chunk)" and carries
// no node -- it just means "nothing to jump to yet".
void populate_struct_container_combo() {
    if (g_app == nullptr || g_app->hwnd_struct_container_combo == nullptr) {
        return;
    }
    HWND combo = g_app->hwnd_struct_container_combo;
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(select a chunk)"));
    SendMessageW(combo, CB_SETITEMDATA, 0, static_cast<LPARAM>(-1));

    if (!g_app->struct_root) {
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
        return;
    }

    // Each row shows "0xOFFSET  FOURCC (vNN)  (ResolvedTypeName)" so the raw
    // chunk id (its byte offset in the entry, matching what the hex view and
    // the tree's own "@0x..." suffix show), its fourcc+version, and its
    // resolved schema name are all visible without opening the tree first.
    // ("Header" is the one row with a placeholder typeName of "PF" rather
    // than a chunk schema -- it's the PF header entry, not a real chunk.)
    for (const auto& child : g_app->struct_root->children) {
        if (!child) continue;
        wchar_t buf[512];
        // name/typeName are ArenaNet fourcc/type identifiers -- always ASCII
        // (see the same assumption in struct_tree.cpp's format_label).
        std::wstring name = castlemist::core::from_ascii(child->name);
        std::wstring type = castlemist::core::from_ascii(child->typeName);
        swprintf(buf, 512, L"0x%zX  %ls  (%ls)", child->offset, name.c_str(), type.c_str());
        int idx = static_cast<int>(SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(buf)));
        if (idx >= 0) {
            SendMessageW(combo, CB_SETITEMDATA, idx, static_cast<LPARAM>(child->offset));
        }
    }
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
}

// The combo's CBN_SELCHANGE handler: jump the Structure tree straight to the
// chosen chunk. No re-parse -- the tree already holds every chunk this entry
// has, this just scrolls to and selects the matching node (see
// struct_tree::select_chunk_by_offset).
void on_struct_container_changed() {
    if (g_app == nullptr || g_app->hwnd_struct_container_combo == nullptr) {
        return;
    }
    int sel = static_cast<int>(SendMessageW(g_app->hwnd_struct_container_combo, CB_GETCURSEL, 0, 0));
    if (sel <= 0) {
        return;
    }
    LRESULT data = SendMessageW(g_app->hwnd_struct_container_combo, CB_GETITEMDATA, sel, 0);
    if (data == CB_ERR || data < 0) {
        return;
    }
    castlemist::structtree::select_chunk_by_offset(g_app->hwnd_struct_tree, static_cast<size_t>(data));
}

// A map entry's preview text: world_summary (counts only, no geometry) of
// world::load_world on a private Gw2Dat, plus where the map is viewed and
// exported. Runs on the extract thread; never throws.
std::wstring map_preview_text(const std::string& dat_path, uint32_t file_id) {
    std::string body;
    try {
        auto tpl = castlemist::tpl::get_or_auto_load();
        if (!tpl) {
            body = "No struct template (gw2_packfile.json) is loaded, so the map cannot be summarised.\n"
                   "Use File > Load Struct JSON... first.";
        } else if (file_id == 0) {
            body = "This entry has no file id, so the map cannot be summarised.";
        } else {
            Gw2Dat dat;
            load_dat_file(dat, dat_path);
            body = castlemist::world::world_summary(castlemist::world::load_world(dat, file_id, *tpl)).dump(2);
        }
    } catch (const std::exception& e) {
        body = std::string("The map's summary could not be built: ") + e.what();
    } catch (...) {
        body = "The map's summary could not be built.";
    }
    std::string text = "Map " + std::to_string(file_id) + " (mapc/area).\n\n"
                       "Open it with " + castlemist::ui::shell::menu_place("tools.map-window") + "; export it with File > Export World (Map)...\n\n"
                       "The numbers are of all the file holds, every festival and every version of a building at once.\n\n"
                       "world_summary:\n" + body + "\n";
    std::wstring w = utf8_to_wide(text), out;
    out.reserve(w.size() + w.size() / 16);
    for (wchar_t c : w) {   // the edit control wants CRLF
        if (c == L'\n') out += L'\r';
        out += c;
    }
    return out;
}

namespace {

// The window the Structure tab's reader posts its results to (WM_APP_STRUCT_READ).
std::atomic<HWND> g_struct_read_target{nullptr};

// The Structure tab's reader: the template load and the read run on its worker,
// and the result comes back as WM_APP_STRUCT_READ (apply_struct_read below).
StructReader& struct_reader() {
    static StructReader reader([](std::unique_ptr<StructRead> read) {
        const HWND target = g_struct_read_target.load();
        StructRead* raw = read.release();
        if (target == nullptr || !PostMessageW(target, WM_APP_STRUCT_READ, 0, reinterpret_cast<LPARAM>(raw)))
            delete raw;  // the window is gone: nobody is left to take it
    });
    return reader;
}

} // namespace

void clear_struct_tree() {
    if (g_app == nullptr) {
        return;
    }
    struct_reader().cancel();  // a read still running is for an entry that is no longer open
    castlemist::structtree::clear(g_app->hwnd_struct_tree);
    g_app->struct_tree_dirty = false;
    if (g_app->struct_root) {
        g_app->struct_root.reset();
        populate_struct_container_combo();
    }
}

void stop_struct_reads() {
    g_struct_read_target.store(nullptr);
    struct_reader().cancel();
    if (g_app && g_app->hwnd_main) drain_posted<StructRead>(g_app->hwnd_main, WM_APP_STRUCT_READ);
}

// Reads current_entry.decompressed against the loaded JSON struct template
// and shows it in the "Structure" tab. Mirrors the same tpl-or-nothing pattern
// build_model_preview already use: the app works with no template loaded, the
// tree just explains why it's empty instead of showing one.
//
// The struct template can be a multi-megabyte JSON file, so the read runs on
// the reader's worker thread: the tab says it is reading, and
// apply_struct_read() fills it when WM_APP_STRUCT_READ arrives. Only
// populate_struct_tree_if_visible() and a template reload call this, and only
// when the Structure tab is actually the one on screen; see that function and
// its callers (relayout()'s TCN_SELCHANGE path, and here once per fresh
// selection).
void populate_struct_tree() {
    if (g_app == nullptr) {
        return;
    }
    g_app->struct_tree_dirty = false;
    g_app->struct_root.reset();
    populate_struct_container_combo();
    const std::vector<uint8_t>& bytes = g_app->current_entry().decompressed;
    if (bytes.empty()) {
        struct_reader().cancel();
        castlemist::structtree::clear(g_app->hwnd_struct_tree);
        return;
    }

    castlemist::structtree::set_message(g_app->hwnd_struct_tree, L"Reading this file...");
    // The worker gets its own copy of the bytes: the entry can be replaced while it
    // reads. A file that is not a packfile is refused by its first bytes, so only
    // those are copied (a movie is 100 MB), when the template is known to be the
    // packfile kind.
    size_t take = bytes.size();
    if (!(bytes.size() >= 12 && bytes[0] == 'P' && bytes[1] == 'F')) {
        const auto tpl = castlemist::tpl::get();
        const auto format = tpl && tpl->is_object() ? tpl->find("format") : nlohmann::json::const_iterator();
        if (tpl && tpl->is_object() && format != tpl->end() && *format == "gw2packfile") take = std::min<size_t>(take, 16);
    }
    g_struct_read_target.store(g_app->hwnd_main);
    struct_reader().start(std::make_shared<const std::vector<uint8_t>>(bytes.begin(), bytes.begin() + take));
}

void apply_struct_read(std::unique_ptr<StructRead> read) {
    if (g_app == nullptr || !read || !struct_reader().current(*read)) {
        return;  // for an entry that is no longer open, or replaced by a newer read
    }
    if (read->no_template) {
        castlemist::structtree::set_message(g_app->hwnd_struct_tree,
            L"No struct template is loaded.\r\n"
            L"Use File -> Load Struct JSON... (gw2_packfile.json) to enable the parsed structure tree.");
        return;
    }
    if (!read->file || !read->file->root()) {
        std::wstring werror(read->error.begin(), read->error.end());
        castlemist::structtree::set_message(g_app->hwnd_struct_tree,
            L"Could not parse this entry against the loaded template:\r\n" + werror);
        return;
    }

    castlemist::structtree::set_tree(g_app->hwnd_struct_tree, read->file);

    // The "Chunk:" combo is a navigator over THIS entry's own parsed tree, so
    // it's rebuilt on every fresh parse (new entry selected, or the template
    // got reloaded and changed what's here) -- not just once like the old
    // template-wide fileTypes list used to be.
    g_app->struct_root = read->file->root();
    populate_struct_container_combo();
}

void populate_struct_tree_if_visible() {
    if (g_app == nullptr || g_app->hwnd_tab == nullptr || g_app->hwnd_struct_tree == nullptr) {
        return;
    }
    if (!g_app->struct_tree_dirty) {
        return; // already up to date for the current entry -- nothing to do
    }
    int sel = TabCtrl_GetCurSel(g_app->hwnd_tab);
    if (sel != static_cast<int>(MiddleTab::Structure)) {
        return; // Structure tab isn't showing -- defer the parse until it is
    }
    populate_struct_tree();
}

// Applies a (freshly extracted or failed) entry to the UI. Called only from
// the main thread: either synchronously right after a same-thread extract
// (there isn't one anymore, but kept generic) or from the WM_APP_EXTRACT_DONE
// handler once a background result's generation is confirmed current.
std::array<castlemist::ripper::DyeChoice, 4>& current_dyes() {
    return g_app->dye_in_shader ? g_app->shader_dyes : g_app->armor_dyes;
}

std::array<castlemist::ripper::DyeChoice, 4> worn_dyes() {
    std::array<castlemist::ripper::DyeChoice, 4> out = current_dyes();
    if (g_app->dye_in_shader)
        for (size_t ch = 0; ch < out.size(); ++ch)
            if (out[ch].color_id == 0 && g_app->own_dyes[ch].color_id != 0) out[ch] = g_app->own_dyes[ch];
    return out;
}

bool put_on_door_dyes() {
    if (!g_app->dye_in_shader) return false;
    const castlemist::cschema::DoorSkin* door = door_of_entry(g_app->current_mft_index);
    if (!door) return false;
    bool some = false;
    for (size_t ch = 0; ch < door->dyes.size(); ++ch) {
        g_app->own_dyes[ch] = {door->dyes[ch], static_cast<int>(door->materials[ch])};
        some = some || door->dyes[ch] != 0;
    }
    return some;
}

namespace {

// A mount's (shader-dyed model's) dyes: worn_dyes() as the hsmnt*
// uniforms, into the reconstruction and Shader mode through the model, and into
// Game 1:1 as overrides. Colour 0 (or one the dye list lacks) stays as authored.
castlemist::ripper::ShaderUniforms shader_dye_uniforms_now() {
    namespace rp = castlemist::ripper;
    std::array<std::optional<rp::ColorMatrix>, 4> m;
    const auto worn = worn_dyes();
    const auto dyes = rp::preview_dyes(worn);
    for (size_t ch = 0; ch < 4; ++ch)
        if (worn[ch].color_id != 0 && ch < dyes.size() && dyes[ch].shift && dyes[ch].color_id == worn[ch].color_id)
            m[ch] = rp::dye_matrix(*dyes[ch].shift);
    return rp::shader_dye_uniforms(m);
}

// The see-through surfaces of the model on show that the atlas or a dye changes (extract/see_through.h)
// take up to seconds: the model is shown without, or with those of the last dyes, and they are put in when
// ready. One of these holds all a bake reads, so that an export can finish it on the spot.
struct SurfaceJob {
    std::shared_ptr<const ModelPreview> source;   // armor_pristine: nobody writes to it
    std::vector<ModelMaterialCPU> materials;
    std::vector<uint32_t> which;
    std::shared_ptr<const castlemist::ripper::ArmorPreviewTextures> atlas;   // null: dyes in the shader
    std::weak_ptr<ModelPreview> shown;

    /// The surfaces, made at the first call that is not stopped.
    const std::vector<castlemist::extract::Surface>* get(const castlemist::extract::StopFn& stop) {
        std::lock_guard<std::mutex> lock(m_);
        if (!done_) {
            made_ = castlemist::extract::make_surfaces(*source, materials, which, atlas ? &atlas->diffuse : nullptr,
                                                       atlas && atlas->normal ? &*atlas->normal : nullptr, stop);
            if (stop && stop()) return nullptr;
            done_ = true;
        }
        return &made_;
    }

private:
    std::mutex m_;
    bool done_ = false;
    std::vector<castlemist::extract::Surface> made_;
};
std::shared_ptr<SurfaceJob> g_surface_job;   // the window thread's: null when nothing is awaited
uint64_t g_surface_id = 0;

LatestJobRunner& surface_runner() {
    static LatestJobRunner runner;
    return runner;
}

void drop_surface_job() {
    g_surface_job.reset();
    surface_runner().cancel(++g_surface_id);
}

void start_surface_job(std::vector<uint32_t> which, std::shared_ptr<const castlemist::ripper::ArmorPreviewTextures> atlas) {
    drop_surface_job();
    if (which.empty()) return;
    const auto job = std::make_shared<SurfaceJob>();
    job->source = g_app->armor_pristine;
    job->materials = g_app->current_entry().model->materials;
    job->which = std::move(which);
    job->atlas = std::move(atlas);
    job->shown = g_app->current_entry().model;
    g_surface_job = job;
    surface_runner().submit(g_surface_id, [job, hwnd = g_app->hwnd_main](const LatestJobRunner::Token& token) {
        try {
            if (job->get([&token] { return token.superseded(); }))
                PostMessageW(hwnd, WM_APP_SURFACES_DONE, static_cast<WPARAM>(token.id()), 0);
        } catch (const std::exception&) {}   // shown without
    });
}

/// The surfaces @p model has, to show until new ones are ready: a veil does not turn solid at every dye.
std::vector<castlemist::extract::Surface> take_surfaces(ModelPreview& model) {
    std::vector<castlemist::extract::Surface> out;
    for (size_t i = 0; i < model.materials.size(); ++i) {
        const ModelMaterialCPU& m = model.materials[i];
        if (m.surfaceTex < 0 || static_cast<size_t>(m.surfaceTex) >= model.textures.size()) continue;
        out.push_back({static_cast<uint32_t>(i), true, std::move(model.textures[static_cast<size_t>(m.surfaceTex)]), m.surfaceUv});
    }
    return out;
}

void put_back(ModelPreview& model, std::vector<castlemist::extract::Surface>&& last, const std::vector<uint32_t>& which) {
    for (castlemist::extract::Surface& s : last)
        if (std::find(which.begin(), which.end(), s.material) != which.end()) castlemist::extract::put_surface(model, std::move(s));
}

bool apply_shader_dyes() {
    namespace rp = castlemist::ripper;
    const rp::ShaderUniforms u = shader_dye_uniforms_now();
    ModelPreview& model = *g_app->current_entry().model;
    std::vector<uint32_t> later;
    auto last = take_surfaces(model);
    rp::set_shader_dyes(model, *g_app->armor_pristine, u, &later);
    put_back(model, std::move(last), later);
    start_surface_job(std::move(later), nullptr);
    apply_material_edits(model, &u);
    castlemist::render::refresh_model_materials(model);
    castlemist::gw2bgfxview::set_uniform_overrides(u);
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, &model);
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
    return true;
}

} // namespace

void on_surfaces_done(uint64_t id) {
    if (!g_app || id != g_surface_id || !g_surface_job) return;   // another model or dye since
    const std::shared_ptr<SurfaceJob> job = std::move(g_surface_job);
    g_surface_job.reset();
    const std::shared_ptr<ModelPreview> model = g_app->current_entry().model;
    if (!model || job->shown.lock() != model) return;
    for (const auto& s : *job->get({})) castlemist::extract::put_surface(*model, castlemist::extract::Surface(s));
    castlemist::render::refresh_model_materials(*model);
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, model.get());
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
}

std::shared_ptr<ModelPreview> copy_shown_model() {
    if (g_surface_job) {   // the rest of the second it takes
        g_surface_job->get({});
        on_surfaces_done(g_surface_id);
    }
    return std::make_shared<ModelPreview>(*g_app->current_entry().model);
}

bool rebake_armor_dyes() {
    if (!g_app || !g_app->armor_pristine || !g_app->current_entry().model || !g_app->dat_loaded) return false;
    if (g_app->dye_in_shader) return apply_shader_dyes();
    try {
        const ModelPreview& pristine = *g_app->armor_pristine;
        auto atlas = castlemist::ripper::build_armor_preview(g_app->data_gw2, g_app->current_mft_index, pristine,
                                                             castlemist::ripper::preview_dyes(g_app->armor_dyes));
        if (!atlas) return false;
        // In place: the texture panel and the animation UI hold pointers to this
        // model. Only what apply_armor_preview changes is put back first.
        ModelPreview& model = *g_app->current_entry().model;
        auto last = take_surfaces(model);
        model.textures = pristine.textures;
        model.materials = pristine.materials;
        model.gameMaterials = pristine.gameMaterials;
        std::vector<uint32_t> later;
        castlemist::ripper::apply_armor_preview(model, *atlas, &later);
        put_back(model, std::move(last), later);
        apply_material_edits(model, nullptr);
        castlemist::render::refresh_model_materials(model);
        castlemist::gw2bgfxview::set_atlas_textures(&atlas->diffuse, atlas->normal ? &*atlas->normal : nullptr);
        castlemist::texpanel::set_model(g_app->hwnd_tex_info, &model);
        start_surface_job(std::move(later),
                          std::make_shared<const castlemist::ripper::ArmorPreviewTextures>(std::move(*atlas)));
    } catch (const std::exception&) {
        return false;
    }
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
    return true;
}

void stop_audio() {
    if (g_app == nullptr) return;
    stop_model_sounds();
    castlemist::snd::unload();  // a scrub then loads the next entry's clip, not this one
    // A viewer's sound still decoding for the replaced entry is not started when it
    // comes back: the shell closes that viewer only when it drains its events, later.
    castlemist::snd::next_playback_generation();
    KillTimer(g_app->hwnd_main, TIMER_AUDIO);
    g_app->audio_seek_dragging = false;
    g_app->audio_sel_info = castlemist::snd::ClipInfo{}; // drop the previous clip's duration
}

void bind_app_state(AppState* app) { g_app = app; }

void announce_entry_opened(uint32_t mft_index) {
    stop_audio();
    shell::Event opened{shell::EventKind::EntryOpened};
    opened.mft_index = mft_index;
    shell::notify(opened);
}

void show_made_model(std::shared_ptr<ModelPreview> model, std::string title, std::string note) {
    // As for a loose file (open_loose_file_path): an extraction still in flight is for the
    // row shown before, and must not replace this.
    g_app->preview_request.invalidate();
    cancel_preview_extract();
    show_loading(false, 0);
    ExtractedEntry e;
    e.kind = PreviewKind::Model;
    e.model = std::move(model);
    apply_extracted_entry(UINT32_MAX, std::move(e));
    g_app->made_title = std::move(title);
    g_app->made_note = std::move(note);
    castlemist::info::show_made_info(g_app->hwnd_info, g_app->current_entry(), utf8_to_wide(g_app->made_title),
                                     utf8_to_wide(g_app->made_note));
    shell::Event applied{shell::EventKind::EntryApplied};
    applied.mft_index = UINT32_MAX;
    shell::notify(applied);
}

namespace {

/// The dyes and the user's own material values on the model on show, before the views take it.
void dress_shown_model(uint32_t mft_index) {
    castlemist::gw2bgfxview::set_atlas_textures(nullptr, nullptr);
    castlemist::gw2bgfxview::set_uniform_overrides({});
    g_app->armor_pristine.reset();
    g_app->armor_channels = {};
    g_app->dye_in_shader = false;
    g_app->own_dyes = {{{0, 0}, {0, 0}, {0, 0}, {0, 0}}};
    if (!g_app->current_entry().model) return;
    // Character armor samples an atlas the game composites at runtime;
    // without a stand-in it previews flat white in every mode.
    if (g_app->dat_loaded && mft_index != UINT32_MAX) {
        try {
            ModelPreview& model = *g_app->current_entry().model;
            if (auto atlas = castlemist::ripper::build_armor_preview(
                    g_app->data_gw2, mft_index, model, castlemist::ripper::preview_dyes(g_app->armor_dyes))) {
                g_app->armor_pristine = std::make_shared<ModelPreview>(model);
                g_app->armor_channels = atlas->channels;
                std::vector<uint32_t> later;
                castlemist::ripper::apply_armor_preview(model, *atlas, &later);
                castlemist::gw2bgfxview::set_atlas_textures(&atlas->diffuse,
                                                            atlas->normal ? &*atlas->normal : nullptr);
                start_surface_job(std::move(later), std::make_shared<const castlemist::ripper::ArmorPreviewTextures>(
                                                        std::move(*atlas)));
            }
        } catch (const std::exception&) { /* preview as authored */ }
    }
    // A mount dyes in its shader: shows as authored until a dye is
    // picked, so only its channels are noted here.
    if (!g_app->armor_pristine && castlemist::ripper::has_shader_dyes(*g_app->current_entry().model)) {
        g_app->armor_pristine = std::make_shared<ModelPreview>(*g_app->current_entry().model);
        g_app->armor_channels = castlemist::ripper::shader_dye_channels(*g_app->current_entry().model);
        g_app->dye_in_shader = true;
        // Dyes picked on an earlier mount carry over, as armor's do. A door wears its own until then.
        put_on_door_dyes();
        const auto worn = worn_dyes();
        if (std::any_of(worn.begin(), worn.end(), [](const castlemist::ripper::DyeChoice& d) { return d.color_id != 0; })) {
            const auto u = shader_dye_uniforms_now();
            std::vector<uint32_t> later;
            castlemist::ripper::set_shader_dyes(*g_app->current_entry().model, *g_app->armor_pristine, u, &later);
            start_surface_job(std::move(later), nullptr);
            castlemist::gw2bgfxview::set_uniform_overrides(u);
        }
    }
    dye_dialog_model_changed();
    {
        const auto u = g_app->dye_in_shader ? shader_dye_uniforms_now() : castlemist::ripper::ShaderUniforms{};
        material_edits_model_loaded(mft_index, g_app->dye_in_shader ? &u : nullptr);
    }
}

/// The texture panel lists what the model on show has.
void list_shown_textures() {
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, g_app->current_entry().model.get());
    const bool on = castlemist::texpanel::row_count(g_app->hwnd_tex_info) > 0 && g_app->show_tex_panel;
    SendMessageW(g_app->hwnd_tex_panel, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

} // namespace

bool show_with_materials(std::shared_ptr<ModelPreview> model, uint64_t material_set) {
    if (!g_app || !model || !g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Model || g_app->anim_host_base) return false;
    namespace gv = castlemist::gw2bgfxview;
    drop_surface_job();
    if (g_app->bgfx_model_loaded && gv::has_model()) {   // it comes back as it was turned (sync_bgfx_view)
        if (g_app->bgfx_view_active) carry_anim_from_bgfx();
        g_app->bgfx_turn_kept = gv::view_turn();
    }
    g_app->bgfx_model_loaded = false;
    g_app->material_set = material_set;
    // Another model for whoever keeps the one before: exports that run, the panels.
    g_app->current_entry().model = std::move(model);
    dress_shown_model(g_app->current_mft_index);
    castlemist::render::swap_model(*g_app->current_entry().model);
    castlemist::render::set_mode(g_app->model_mode);
    list_shown_textures();
    populate_lod_controls();
    sync_anim_timer();
    request_entry_info_refresh();
    if (g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
    return true;
}

void apply_extracted_entry(uint32_t mft_index, ExtractedEntry&& entry) {
    if (g_app == nullptr) {
        return;
    }

    drop_surface_job();
    wake_lost_views();
    g_app->clear_loose(); // open_loose_file_path() sets it again after this
    stop_audio(); // stop any audio from the previously selected entry
    // MUST happen before current_entry is replaced: the Bink player reads the
    // movie in place out of the old entry's `decompressed` buffer.
    stop_video();
    g_app->current_mft_index = mft_index;  // already so for a list click; GW2_AUTOLOAD comes straight here

    g_app->set_current_entry(std::move(entry));
    g_app->has_loaded_entry = true;
    g_app->anim_host_base = 0;   // anim_show_host sets it again after this
    g_app->material_set = 0;
    g_app->game_view_error.clear();
    update_game_view_state();

    castlemist::hex::set_data(g_app->hwnd_hex_before, g_app->current_entry().compressed.data(),
                      g_app->current_entry().compressed.size());
    castlemist::hex::set_data(g_app->hwnd_hex_after, g_app->current_entry().decompressed.data(),
                      g_app->current_entry().decompressed.size());
    // Lazy: mark the struct tree stale for this entry, but only actually parse
    // it (template load + binary walk) if the Structure tab happens to be the
    // one showing right now. If the user is looking at another tab, the parse
    // is deferred until they click into Structure -- see TCN_SELCHANGE in
    // window_proc.cpp / relayout().
    g_app->struct_tree_dirty = true;
    populate_struct_tree_if_visible();

    // One choke point for the texture panel: every branch below either leaves it
    // empty or refills it, and clearing here also releases the previous model's
    // thumbnail bitmaps at the same moment its pixels go away.
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, nullptr);

    // Route the decoded payload to whichever preview surface fits its type.
    switch (g_app->current_entry().kind) {
    case PreviewKind::Image:
        castlemist::render::clear_model();
        update_preview_texture();
        break;
    case PreviewKind::Model:
        castlemist::gfx::clear_texture();
        // A different entry is on screen now, so the "Game 1:1" surface has to
        // reload. Deferred to its next paint rather than done here: the view is
        // usually hidden, and loading a model it is not showing costs a full
        // archive read and a pile of GPU uploads for nothing.
        g_app->bgfx_model_loaded = false;
        dress_shown_model(mft_index);
        if (g_app->current_entry().model) {
            castlemist::render::set_model(*g_app->current_entry().model);
            home_main_view();
            // set_model hands the surface to the model but leaves any loaded
            // scene standing behind it; the "Map" toggle brings it back.
            SendMessageW(g_app->hwnd_show_map, BM_SETCHECK, BST_UNCHECKED, 0);
            // A standalone skin/model has no env of its own -> light it with the
            // baked GW2-daylight rig (clears any rig left over from a map view).
            castlemist::render::clear_environment_rig();
            castlemist::render::set_mode(g_app->model_mode);
            // Restore the skeleton toggle; disable + uncheck it for rig-less models.
            bool has_skel = castlemist::render::has_skeleton();
            EnableWindow(g_app->hwnd_skel_toggle, has_skel);
            bool on = has_skel && g_app->show_skeleton;
            SendMessageW(g_app->hwnd_skel_toggle, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
            castlemist::render::set_show_skeleton(on);
            // Per-submesh texture panel (bottom right). Built from the ModelPreview
            // rather than the renderer because the decoded RGBA, the material
            // bindings and the submesh list all live here -- the GPU side only ever
            // sees the two textures it binds. The toggle persists across models, but
            // a model whose textures didn't resolve has nothing to show.
            list_shown_textures();

            // Populate the animation clip selector (item 0 = bind pose).
            stop_anim_timer();
            SendMessageW(g_app->hwnd_anim_play, BM_SETCHECK, BST_UNCHECKED, 0);
            castlemist::render::set_playing(false);
            // Keep the "Game 1:1" surface in step: a new entry must not inherit
            // the previous model's playback state on either view.
            castlemist::gw2bgfxview::set_playing(false);
            castlemist::gw2bgfxview::set_animation(-1);
            castlemist::render::set_playback_speed(1.0f);
            castlemist::gw2bgfxview::set_playback_speed(1.0f);
            SendMessageW(g_app->hwnd_anim_combo, CB_RESETCONTENT, 0, 0);
            int nclips = castlemist::render::animation_count();
            g_app->anim_seek_dragging = false;
            // Any clip, rig or not: a rig-less model's clips can still move its materials
            // (clip_material_anim.h), and item 0 is then the materials' rest state.
            if (nclips > 0) {
                // Item 0 = bind pose / rest, 1..nclips = embedded clips.
                SendMessageW(g_app->hwnd_anim_combo, CB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>(castlemist::render::has_skeleton() ? L"Bind pose (rest)"
                                                                                           : L"Rest (no clip)"));
                for (int i = 0; i < nclips; ++i) {
                    // The name comes out of the archive: checked UTF-8, cut to 95
                    // units with an ellipsis, "clip" when empty or invalid (R19 H2;
                    // a fixed buffer used to be passed on unterminated when the
                    // conversion failed).
                    const char* nm = castlemist::render::animation_name(i);
                    std::wstring item = castlemist::core::utf8_label(nm ? nm : "", 95, L"clip");
                    wchar_t dur[64];
                    swprintf(dur, 64, L"  (%.2fs)", castlemist::render::animation_duration(i));
                    item += dur;
                    SendMessageW(g_app->hwnd_anim_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
                }
                SendMessageW(g_app->hwnd_anim_combo, CB_SETCURSEL, 0, 0);
                castlemist::render::set_animation(-1);
            }
            update_anim_seek_ui(true);
            populate_lod_controls();
            update_gizmo_readout();
            // Baked particle/light effects run on their own spawn timers, so keep
            // repainting the model surface even when no animation is playing --
            // that's what makes an idle weapon's fire keep blazing.
            // A Shader-mode material scrolling its UVs needs the tick as well (sync_anim_timer).
            sync_anim_timer();
        } else {
            castlemist::render::clear_model();
            if (castlemist::tpl::get_or_auto_load()) {
                // A template IS loaded, so build_model_preview() ran and still
                // came back null -- genuinely nothing to show (no mesh AND no
                // skeleton), not the "no template" case below.
                SetWindowTextW(g_app->hwnd_text_preview,
                               L"This is a .modl model, but it has no mesh and no skeleton to preview.");
            } else {
                SetWindowTextW(g_app->hwnd_text_preview,
                               L"This is a .modl model, but no struct template is loaded.\r\n"
                               L"Use File -> Load Struct JSON... (gw2_packfile.json) to enable model preview.");
            }
        }
        break;
    case PreviewKind::Map:
        // A map previews as text: its world_summary, built on the extract
        // thread (map_preview_text). It is viewed in the Map Window and
        // exported with File > Export World (Map)...
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        SetWindowTextW(g_app->hwnd_text_preview,
                       g_app->current_entry().text_preview.empty()
                           ? (L"This is a map (mapc/area).\r\n\r\nOpen it with " + castlemist::ui::shell::menu_place_w("tools.map-window") +
                              L", or export it with File > Export World (Map)...").c_str()
                           : g_app->current_entry().text_preview.c_str());
        break;
    case PreviewKind::Text:
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        SetWindowTextW(g_app->hwnd_text_preview, g_app->current_entry().text_preview.c_str());
        break;
    case PreviewKind::Strs: {
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        // Tabular preview: one row per string record (#, textId, encoding, bytes,
        // text). The file's baseTextId comes from the txtm-derived textbase map, so
        // rows carry real global textIds and packed records can be RC4-decrypted.
        std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, mft_index + 1);
        long long base = castlemist::skeys::base_for_fileids(fids);
        populate_strs_table(g_app->current_entry().decompressed, base);
        break;
    }
    case PreviewKind::Audio: {
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        const auto& clips = g_app->current_entry().audio_clips;
        fill_audio_combo(clips);
        update_audio_info(0);
        update_audio_seek_ui(true);
        break;
    }
    case PreviewKind::Video: {
        castlemist::render::clear_model();
        castlemist::gfx::clear_texture();
        // The stream plays directly out of current_entry.decompressed -- no copy,
        // no temp file, which matters when a cinematic is ~100 MB.
        std::wstring err = start_video(g_app->current_entry());
        SetWindowTextW(g_app->hwnd_text_preview, video_info_text(g_app->current_entry().video, err).c_str());
        break;
    }
    case PreviewKind::Cinematic: {
        castlemist::render::clear_model();
        castlemist::gfx::clear_texture();
        populate_video_clips();
        std::wstring err = g_app->current_entry().cinp_video_ids.empty()
                               ? L"this cinematic references no movie"
                               : start_cinp_video(0);
        SetWindowTextW(g_app->hwnd_text_preview,
                       cinematic_info_text(g_app->current_entry(), err).c_str());
        break;
    }
    case PreviewKind::StarField:
        // The star map (star_view.cpp) keeps its own copy of the stars and atlas;
        // the text surface carries the summary, or the error of a file that did not read.
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        star_view_set_entry(&g_app->current_entry().star_field);
        SetWindowTextW(g_app->hwnd_text_preview, g_app->current_entry().text_preview.c_str());
        break;
    case PreviewKind::Content: {
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        g_app->content_sub = ExtractedEntry{};
        g_app->content_sub_loaded = false;
        // Master = content types; child (entries) + detail (preview) fill on click.
        populate_content_master();
        SetWindowTextW(g_app->hwnd_text_preview, g_app->current_entry().text_preview.c_str());
        break;
    }
    default:
        castlemist::gfx::clear_texture();
        castlemist::render::clear_model();
        SetWindowTextW(g_app->hwnd_text_preview, L"(no preview available for this entry)");
        break;
    }

    castlemist::info::show_entry_info(g_app->hwnd_info, g_app->data_gw2, mft_index, g_app->current_entry(),
                                      map_names_text_for(mft_index) + map_pictures_text_for(mft_index) + content_links_text(mft_index) +
                                          asset_path_text(mft_index) +
                                      name_guess_text(mft_index) + submesh_names_text() +
                                          asset_age_text(mft_index));
    set_export_enabled(true);
    // Swap in the surface that matches this entry's type. relayout() draws a frame
    // only when a surface changed size, so the invalidations below are what paint
    // the new entry: one frame on whichever surface is shown (a hidden one gets no
    // WM_PAINT). The Game 1:1 view loads the model on that paint (sync_bgfx_view).
    relayout();
    InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

namespace {

// The one preview extract worker. It runs only the newest selection's job: one not yet
// started is dropped when another row is picked, and the running one stops at its next
// check (after the read, after the parse), so holding Down through the list no longer
// stacks up a full extract per row passed (UI2 audit F4). A job's id is the request's
// generation, the same number settle_extract_result matches results against.
LatestJobRunner& extract_runner() {
    static LatestJobRunner runner;
    return runner;
}

} // namespace

void cancel_preview_extract() {
    if (g_app != nullptr) extract_runner().cancel(g_app->preview_request.generation);
}

bool finish_entry_reads(int ms) {
    const bool surfaces = surface_runner().finish(ms);
    const bool entry = extract_runner().finish(ms) && surfaces;
    return struct_reader().finish(ms) && entry;
}

void on_entry_selected(uint32_t mft_index) {
    if (g_app == nullptr || mft_index >= g_app->data_gw2.mft_data_list.size()) {
        return;
    }

    // A fresh mouse click on a new row emits both LVN_ITEMCHANGED and NM_CLICK
    // for it; skip the duplicate while that exact row's extraction is still in
    // flight (until its worker reports, success or failure). Re-clicking a row
    // that has already finished loading -- or failed to -- reloads it, which is
    // the point of also listening to NM_CLICK/NM_DBLCLK.
    if (!g_app->preview_request.start(mft_index)) {
        return;
    }

    uint64_t generation = g_app->preview_request.generation;
    g_app->current_mft_index = mft_index;

    // Immediately wipe the previous entry's data from all three content panels
    // so nothing stale lingers while the new entry decodes in the background;
    // the WM_APP_EXTRACT_DONE handler refills them once it's ready.
    drop_surface_job();
    stop_video(); // the Bink stream reads out of the buffer we're about to free
    g_app->set_current_entry({});
    g_app->has_loaded_entry = false;
    set_export_enabled(false);
    castlemist::hex::set_data(g_app->hwnd_hex_before, nullptr, 0);
    castlemist::hex::set_data(g_app->hwnd_hex_after, nullptr, 0);
    clear_struct_tree(); // nothing stale to lazily repopulate yet
    castlemist::gfx::clear_texture();
    castlemist::render::clear_model();
    castlemist::texpanel::set_model(g_app->hwnd_tex_info, nullptr);
    star_view_set_entry(nullptr);
    SetWindowTextW(g_app->hwnd_text_preview, L"");
    InvalidateRect(g_app->hwnd_preview, nullptr, FALSE);
    InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    show_loading(true, mft_index);
    // The last entry's (or loose file's) details go now, not at the apply, which a failed
    // extraction never reaches: they stood, and copied, under this entry's name. The
    // archive's own header stays.
    g_app->clear_loose();
    castlemist::info::show_dat_info(g_app->hwnd_info, g_app->data_gw2);
    announce_entry_opened(mft_index);

    std::string file_path = g_app->data_gw2.file_info.file_path;
    MftData entry_copy = g_app->data_gw2.mft_data_list[mft_index];
    HWND hwnd_main = g_app->hwnd_main;
    // A model's name guess is worked out on the worker too (name_guess_text takes it),
    // unless the row is named by its asset path, which needs no guess.
    const bool want_guess = g_app->dat_loaded && !g_app->index_asset_paths.contains(mft_index + 1);
    if (IndexMeta::Entry meta; g_app->index_meta.get(mft_index + 1, meta) && meta.container < g_app->idx_cont_names.size() &&
                               g_app->idx_cont_names[meta.container] == "mapc")
        read_map_names();
    // A map entry's summary needs its file id (load_world), and a map shadow's
    // preview all of them; cheap to look up here, where the archive is open.
    std::vector<uint32_t> file_ids = get_by_file_id(g_app->data_gw2, mft_index + 1);
    const uint32_t file_id = file_ids.empty() ? 0 : file_ids.front();

    // Fully self-contained: touches no shared state (own file handle inside
    // extract_entry, copies of everything else). A job a newer selection has
    // replaced stops at its next check and posts nothing: its generation is no
    // longer the request's, so its result would only be discarded on arrival.
    extract_runner().submit(generation, [hwnd_main, generation, mft_index, file_path = std::move(file_path),
                                         entry_copy, file_id, file_ids = std::move(file_ids),
                                         want_guess](const LatestJobRunner::Token& token) {
        auto result = std::make_unique<ExtractResult>();
        result->generation = generation;
        result->mft_index = mft_index;
        try {
            // Indexed overload: lets decompress_raw_entry() consult the
            // gw2index DB (base_id = mft_index + 1) for this entry's real
            // type/container/chunks before falling back to byte-sniffing.
            // The shell's script viewer loads an AMSP's sounds itself (extract/audio_view.h).
            const castlemist::extract::LightSoundScripts light_scripts;
            std::optional<ExtractedEntry> entry =
                extract_entry_indexed(file_path, entry_copy, mft_index, [&token] { return token.superseded(); },
                                      &file_ids);
            if (!entry || token.superseded()) return;
            result->entry = std::move(*entry);
            if (result->entry.kind == PreviewKind::Map)
                result->entry.text_preview = map_preview_text(file_path, file_id);
            result->success = true;
            // The model's name guess, from the bytes just extracted (the guess worker's
            // own producer), with the template the extract used -- read now, as the
            // extract may have loaded it.
            if (want_guess && result->entry.kind == PreviewKind::Model && result->entry.model &&
                !token.superseded()) {
                if (auto tpl = castlemist::tpl::get()) {
                    try {
                        result->name_guess = std::make_shared<const guess::GuessResult>(
                            guess::guess_from_bytes(mft_index + 1, result->entry.decompressed, *tpl));
                        result->name_guess_tpl = std::move(tpl);
                    } catch (...) {
                        // name_guess_text guesses on the UI thread as before.
                    }
                }
            }
        } catch (const std::exception& e) {
            result->success = false;
            result->error_message = e.what();
        }
        if (token.superseded()) return;
        PostMessageW(hwnd_main, WM_APP_EXTRACT_DONE, static_cast<WPARAM>(generation),
                     reinterpret_cast<LPARAM>(result.release()));
    });
}

// Loads a .dat by path and rebinds the whole UI to it. Reusable by File->Open
// and by the index-DB opener (which auto-loads the archive the index references).

} // namespace castlemist::ui
