/// @file
/// @brief What Tools > Mounts and more asks of the app (MountTool::Host).

#include "castlemist/ui/shell_mounts.h"

#include "detail/app_state.h"
#include "detail/collectible_model.h"
#include "detail/dye_list.h"
#include "detail/entry_picture.h"
#include "detail/ride_picks.h"

#include <algorithm>

#include "castlemist/exportgltf/far_copies.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/avatar_manifest.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_riders.h"

namespace castlemist::ui::shell {
namespace {

using Tool = MountTool;
namespace rp = castlemist::ripper;

/// The game hangs a glider on the character: the effect's model lies on one of its bones, and the
/// character plays its gliding clip. The same rule turned round puts the character under the glider.
rp::RiderMount glider_seat(const collect::HeldModel& held) {
    rp::RiderMount m;
    rp::RiderSeat s;
    s.rider_bone = held.bone;
    s.clip = castlemist::model::tokenizeBoneName("uamgfall");
    m.seats.push_back(std::move(s));
    return m;
}

Tool::RiderAnswer seat_rider(Gw2Dat* dat, const Tool::RiderAsk& ask, std::shared_ptr<const rp::RiderLibrary>& library, std::string& library_of) {
    if (!dat || !castlemist::tpl::get_or_auto_load()) return {nullptr, "The archive could not be read."};
    const std::string& path = dat->file_info.file_path;
    const rp::RiderMount hung = ask.glider ? glider_seat(ask.held) : rp::RiderMount{};
    const rp::RiderMount* mount = &hung;
    std::vector<size_t> seats{0};
    if (!ask.glider) {
        if (!library || library_of != path) library = rp::read_rider_library(castlemist::extract::anim_file_reader(*dat)), library_of = path;
        mount = library ? library->of(ask.file) : nullptr;
        seats = mount ? mount->people() : std::vector<size_t>{};
        if (seats.empty()) return {nullptr, "The game puts nobody on this one."};
        seats.resize(1);
    }
    const int body = ask.who - static_cast<int>(RiderWho::First);
    const rp::RiderWish wish = ask.mine ? *ask.mine : rp::plain_rider(*dat, body / 2, body % 2);
    std::string why;
    Tool::RiderAnswer out;
    out.scene = rp::make_rider_scene(*mount, seats, wish, path, why, nullptr, castlemist::extract::host_clip_names(*ask.model));
    if (!out.scene) out.note = "The rider could not be put together: " + why;
    return out;
}

std::string save_model(const Tool::SaveAsk& ask, core::JobProgress& job) {
    ModelPreview model = *ask.model;
    const size_t far_copies = leave_out_export_far_copies(model);
    const std::string extra = far_copies ? " " + castlemist::exportgltf::far_copies_note(far_copies) : std::string();
    if (ask.fbx) {
        rp::VrchatOptions options;
        options.clips.choice = rp::ClipChoice::All;
        options.save_blend = false;
        options.cancel = job.cancel_flag();
        options.progress = &job;
        const rp::VrchatModelReport r = rp::export_vrchat_model(model, ask.path, ask.name, ask.file, options);
        if (job.cancelled()) return "Export cancelled. The folder is not complete: " + r.folder;
        if (!r.ok) return "Not saved: " + r.error;
        if (r.fbx.empty()) return "Saved the .glb, but no .fbx: " + (r.blender.empty() ? std::string("Blender was not found.") : r.blender) + " " + r.folder;
        return "Saved " + r.fbx + " with " + std::to_string(r.clips) + (r.clips == 1 ? " move." : " moves.") + extra;
    }
    job.next("Saving the model and its textures");
    castlemist::exportgltf::GltfExportOptions options;
    options.cancel = job.cancel_flag();
    options.modelFileId = ask.file;
    options.writeTextureLog = true;
    options.unmirror = true;
    const castlemist::exportgltf::GltfExportResult r = castlemist::exportgltf::export_model_gltf(model, ask.path, options);
    if (!r.ok) return job.cancelled() ? "Export cancelled. No file was saved." : "Not saved: " + r.error;
    rp::write_model_humanoid_manifest(model, ask.path);
    return "Saved " + r.glbPath + "." + (r.missingTextures.empty() ? "" : " Some textures are missing; the log beside it names them.") + extra;
}

} // namespace

Tool::Host Tool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.prepare = [](HWND notify) { ensure_content_map(notify); };
    h.map_ready = [] { return !content_map_building() && content_map_current(); };
    // The end of a download of all names counts too: the names came one by one, unseen.
    h.names_epoch = [was = false, ended = uint64_t(0)]() mutable {
        const bool now = names_download_active();
        ended += was && !now;
        was = now;
        return ui::names_epoch() << 16 | ended;
    };
    h.known_name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); };
    h.picture = [](Gw2Dat* dat, uint32_t file, int side, bool model) {
        if (!dat) return Picture{};
        return model ? draw_file_picture(*dat, file, true, side, ripper::ListHead::None).picture : draw_file_icon(*dat, file, side);
    };
    h.model = [models = std::make_shared<CollectibleModels>()](Gw2Dat* dat, uint32_t file) -> ModelAnswer {
        if (!dat) return {nullptr, "The archive could not be opened."};
        CollectibleTool::Ask ask;
        ask.file = file;   // without the content map: as the file has it
        CollectibleTool::Answer got = models->load(*dat, ask);
        return {std::move(got.model), std::move(got.note)};
    };
    h.dye = [](const ModelPreview& model, const DyeChoices& dyes) {
        auto out = std::make_shared<ModelPreview>(model);
        dye_skin(*out, dyes);
        return out;
    };
    h.channels = [](const ModelPreview& model) { return rp::has_shader_dyes(model) ? rp::shader_dye_channels(model) : std::array<bool, 4>{}; };
    h.text = [](Gw2Dat* dat, uint32_t text) {
        return dat ? cmap::GameTexts(cmap::text_source_of(*dat)).read(text).text : std::string();
    };
    h.hold_map = [] {
        acquire_content_map_reader();
        return std::shared_ptr<void>(nullptr, [](void*) { release_content_map_reader(); });
    };
    h.dye_name = [](uint32_t color) { return rp::color_name(color); };
    h.swatch = [](uint32_t color, uint32_t material) -> std::optional<uint32_t> {
        const cmap::Palette* p = rp::dye_palette();
        if (!p) return std::nullopt;
        for (const cmap::PaletteColor& c : p->colors)
            if (c.id == color) {
                const auto rgb = rp::dye_swatch(*p, c, static_cast<int>(material));
                return uint32_t(rgb[0]) << 16 | uint32_t(rgb[1]) << 8 | rgb[2];
            }
        return std::nullopt;
    };
    h.palette = [swatch = h.swatch] {
        std::vector<DyeCell> out;
        if (const cmap::Palette* p = rp::dye_palette())
            for (const cmap::PaletteColor* c : dyes_by_colour(*p)) {
                const std::string name = rp::color_name(c->id);
                const auto rgb = rp::dye_swatch(*p, *c, 0);
                out.push_back({c->id, uint32_t(rgb[0]) << 16 | uint32_t(rgb[1]) << 8 | rgb[2], name.empty() ? "Dye " + std::to_string(c->id) : name});
            }
        return out;
    };
    struct Library {
        std::shared_ptr<const rp::RiderLibrary> seats;
        std::string of;
    };
    h.rider = [library = std::make_shared<Library>()](Gw2Dat* dat, const RiderAsk& ask) { return seat_rider(dat, ask, library->seats, library->of); };
    h.keep = [](const Kept& kept) {
        const std::optional<size_t> place = ride_pick_place(kept.kind);
        if (!place) return;
        RidePick p;
        p.skin = kept.id, p.file = kept.file, p.bone = kept.held.bone, p.clip = kept.held.clip;
        for (size_t i = 0; i < 4; ++i)
            if (kept.dyes[i]) p.dyes[i] = {kept.dyes[i]->color_id, static_cast<uint32_t>(kept.dyes[i]->material)};
        keep_ride_pick(*place, p);
    };
    h.my_character = [] { return offered_rider(); };
    h.save = save_model;
    h.open_file = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    h.open_made = [](std::shared_ptr<ModelPreview> model, const std::string& title, const std::string& note) {
        show_made_model(std::move(model), title, note);
    };
    h.sounds = [path = h.dat_path] { return game_sounds(path()); };
    h.volume = [] { return model_sound_state().volume; };
    h.set_volume = [](int v) { set_model_sound_volume(v); };
    return h;
}

void mounts_of_this_run() { ride_picks_of_this_run(); }

} // namespace castlemist::ui::shell
