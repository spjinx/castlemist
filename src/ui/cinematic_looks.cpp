/// @file
/// @brief The cinematic player's Shader and In-game looks: loads the game's shaders for the actors and
///        the map, after the scene itself is in. Until the actors have theirs, Materials shows.

#include "detail/cinematic_scene.h"
#include "detail/map_window_shadows.h"

#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/render/world_decals.h"
#include "castlemist/render/world_foliage_grid.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/render/world_sky_live.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/world_scene.h"

#include <iterator>

namespace castlemist::ui::shell {
namespace {

namespace rn = castlemist::render;
namespace wd = castlemist::world;

using Textures = std::vector<std::shared_ptr<const CappedTexture>>;

constexpr int kSkyWidth = 2048;

/// Model @p file's game shaders, with what WorldView reads of them. Null: it has none that can be read.
/// @p shine: with the textures of the materials' own normal pass.
std::shared_ptr<ModelPreview> game_materials(Gw2Dat& dat, uint32_t file, uint64_t permutation, bool shine,
                                             std::vector<std::pair<uint32_t, wd::BlitSlots>>& files) {
    ModelLoadOptions o{/*wantGame=*/true, /*decodeTextures=*/false};
    o.permutation = permutation;
    o.resolveAnimImports = false;
    const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, file, o);
    if (!m) return nullptr;
    auto slim = std::make_shared<ModelPreview>();
    slim->gameMaterials = std::move(m->gameMaterials);
    slim->textures = std::move(m->textures);
    for (const ModelMaterialCPU& mat : m->materials) {
        if (mat.texTransforms.empty()) continue;
        ModelMaterialCPU keep;
        keep.index = mat.index;
        keep.texTransforms = mat.texTransforms;
        slim->materials.push_back(std::move(keep));
    }
    for (const GameMaterial& gm : slim->gameMaterials) {
        const auto src = std::find_if(m->materials.begin(), m->materials.end(), [&](const ModelMaterialCPU& x) { return x.index == gm.index; });
        std::vector<GameSamplerCPU> samplers = gm.samplers;
        if (shine && gm.normalPass) samplers.insert(samplers.end(), gm.normalPass->samplers.begin(), gm.normalPass->samplers.end());
        for (const GameSamplerCPU& s : samplers) {
            if (s.global != 0 || s.gameTex < 0 || static_cast<size_t>(s.gameTex) >= slim->textures.size()) continue;
            files.emplace_back(slim->textures[static_cast<size_t>(s.gameTex)].fileId,
                               src == m->materials.end() ? wd::BlitSlots{} : src->blitSlots);
        }
    }
    return slim;
}

size_t bytes_of(const Textures& t) {
    size_t n = 0;
    for (const auto& x : t) n += x->bytes();
    return n;
}

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

} // namespace

bool CinematicPlayer::Scene::build_some() {
    if (!building || !view.game() || !game_ready || !rn::world_shading_uses_game(look)) return false;
    constexpr double kSlice = 8.0;   // ms: a picture asked for meanwhile waits no longer
    view.game()->set_shading(look);
    const int left = view.game()->prepare_shader(last, kSlice);
    // Those left wait for a texture or a trace: the next one that comes starts it again.
    building = left > 0 && left != waiting;
    waiting = left;
    if (building) return true;
    waiting = -1;
    tell_note();
    if (built() == shown) return false;
    shown = built();
    post([](CinematicPlayer& p) { ++p.state_.content; });
    return false;
}

int CinematicPlayer::Scene::built() const {
    const rn::WorldViewStats s = view.game()->stats();
    return s.shaderModels + s.shaderModelsFailed + s.terrainChunksBuilt + s.terrainChunksFailed;
}

void CinematicPlayer::Scene::tell_note() {
    if (!view.game()) return;
    size_t actors = 0;
    for (const auto& [key, am] : models) actors += am.gpu >= 0 && view.game()->actor_state(am.gpu) < 0;
    const int props = view.game()->stats().shaderModelsFailed;
    std::string now;
    if (actors) now = plural(actors, "actor model", "actor models");
    if (props) now += (now.empty() ? "" : ", ") + plural(static_cast<size_t>(props), "map model", "map models");
    if (!now.empty()) now = "Shown as Materials: " + now + ".";
    if (now == note) return;
    note = now;
    post([now](CinematicPlayer& p) { p.state_.look_note = now; });
}

void CinematicPlayer::Scene::load_look() {
    const auto say = [this](size_t n, size_t of) {
        std::string text = look == rn::WorldShading::Shader ? "Getting the Shader look ready" : "Getting the In-game look ready";
        if (of) text += ": " + std::to_string(n) + " of " + std::to_string(of) + " models";
        phase(text);
    };
    say(0, 0);
    const bool shine = play.in_map() && (!finish || finish() != rn::PictureLook::Low);   // else a surface shines as if it were plain
    rn::WorldView::prepare_offscreen();
    const auto scene = world ? world : std::make_shared<const wd::WorldScene>();
    // Shared, as a std::function can be copied.
    const auto grid = std::make_shared<std::unique_ptr<rn::FoliageGrid>>(std::make_unique<rn::FoliageGrid>(rn::build_foliage_grid(*scene)));
    const auto decals = std::make_shared<std::unique_ptr<std::vector<rn::DecalPart>>>(
        std::make_unique<std::vector<rn::DecalPart>>(rn::terrain_decal_parts(*scene)));
    draw_later([this, scene, grid, decals] {
        if (view.game()) return;
        if (rn::WorldView* game = view.open_game(*scene, std::move(*grid), std::move(*decals))) {
            game->set_mirror_files([dat = dat](uint32_t file) {   // the scene's map has them; without a map none is asked for
                const CinematicLive live;
                return wd::read_file_bytes(*dat, file).value_or(std::vector<uint8_t>{});
            });
            return;
        }
        enough_look = true;
        post([](CinematicPlayer& p) { p.look_failed("This graphics card did not start the game's shaders."); });
    });
    // The map's models are here already: only the card needs them again.
    size_t left = 0;
    {
        std::lock_guard<std::mutex> lock(kept_m);
        left = kept.size();
    }
    static constexpr size_t kBatch = 24;
    for (size_t i = 0; i < left; i += kBatch)
        draw_later([this] {
            if (!view.game()) return;
            std::vector<rn::WorldModelLoad> batch;
            {
                std::lock_guard<std::mutex> lock(kept_m);
                const auto end = kept.begin() + static_cast<std::ptrdiff_t>(std::min(kBatch, kept.size()));
                batch.assign(std::make_move_iterator(kept.begin()), std::make_move_iterator(end));
                kept.erase(kept.begin(), end);   // not needed again
            }
            view.game()->add_models(batch);
        });
    draw_later([this] {
        if (!view.game()) return;
        std::vector<rn::WorldEffectLoad> on;
        {
            std::lock_guard<std::mutex> lock(kept_m);
            on = std::exchange(lamps, {});
        }
        view.game()->add_effects(on);
    });
    const auto give = [this](Textures t) {
        if (t.empty()) return;
        const size_t bytes = bytes_of(t);
        draw_later([this, t = std::move(t)] {
            if (view.game()) view.game()->add_textures(t);
            building = true;
        }, bytes);
    };

    std::vector<std::function<void()>> tasks;
    size_t actors = 0;
    for (const auto& [key, am] : models) actors += am.gpu >= 0;
    std::atomic<size_t> actors_left{actors};
    const auto ready = [this] {
        draw_later([this] {
            if (!view.game()) return;
            game_ready = building = true;
            post([](CinematicPlayer& p) { p.look_loaded(); });
        });
    };
    if (!actors) tasks.push_back(ready);
    for (const auto& [key, am] : models) {
        if (am.gpu < 0) continue;
        tasks.push_back([&, file = key.first, model = am.model, gpu = am.gpu] {
            std::shared_ptr<ModelPreview> game;
            std::shared_ptr<const std::vector<rn::ActorPart>> parts;
            Textures t;
            try {
                std::vector<std::pair<uint32_t, wd::BlitSlots>> files;
                game = game_materials(*dat, file, 0, shine, files);
                for (const auto& [id, slots] : files)
                    if (!quit_look() && claim(id)) t.push_back(decode_actor(id));
                parts = rn::cut_actor_shared(*model);
            } catch (...) {
                game.reset();
            }
            give(std::move(t));
            draw_later([this, game, parts, gpu] {
                if (view.game() && parts) view.game()->add_actor(gpu, *parts, game);
            });
            if (--actors_left == 0) ready();
        });
    }
    if (world) {
        tasks.push_back([&] {   // the ground and the water
            std::vector<rn::WorldTerrainGameLoad> ground;
            std::vector<rn::WorldWaterGameLoad> water;
            for (const auto& [amat, positions] : rn::world_terrain_amats(*scene)) {
                if (quit_look()) return;
                rn::WorldTerrainGameLoad l;
                l.amatFileId = amat;
                try {
                    l.game = trace_terrain_game_material(*dat, amat, positions);
                } catch (...) {
                }
                ground.push_back(std::move(l));
            }
            Textures t;
            if (const auto* w = rn::world_water_preset(*scene)) {
                rn::WorldWaterGameLoad l;
                l.amatFileId = w->materialFileId;
                try {
                    l.game = trace_water_game_material(*dat, w->materialFileId, w->textureFileIds.size(), w->constantTokens, w->constantValues);
                } catch (...) {
                }
                water.push_back(std::move(l));
            }
            for (auto& l : rn::world_river_game_loads(*dat, *scene, [&] { return quit_look(); })) water.push_back(std::move(l));
            for (const auto& ids : {rn::world_water_game_texture_ids(*scene), rn::world_terrain_game_texture_ids(*scene)})
                for (uint32_t id : ids)
                    if (!quit_look() && claim(id)) t.push_back(decode_map(id));
            give(std::move(t));
            draw_later([this, ground, water] {
                if (!view.game()) return;
                view.game()->add_terrain_game_materials(ground);
                for (const auto& w : water) view.game()->add_water_game_material(w);
                building = true;
            });
        });
        tasks.push_back([&] {   // the colour filter's tables, and the decals
            for (const auto& ids : {rn::world_filter_table_ids(*scene), rn::decal_texture_ids(*scene)})
                for (uint32_t id : ids)
                    if (!quit_look() && claim(id)) give({decode_map(id)});
        });
        if (scene->environment.shadowFile)
            tasks.push_back([&] {   // the map's baked shadow, behind the live ones
                auto shadow = std::make_shared<rn::WorldShadowMap>();
                if (!read_shadow_map(*dat, scene->environment.shadowFile, *shadow, [&] { return quit_look(); }).empty()) return;
                draw_later([this, shadow] {
                    if (view.game()) view.game()->set_shadow_map(shadow);
                    post([](CinematicPlayer& p) { ++p.state_.content; });
                });
            });
        tasks.push_back([&] {
            try {
                const auto tpl = castlemist::tpl::get_or_auto_load();
                if (!tpl) return;
                castlemist::exportgltf::sky::SkyInputs in;
                in.sky = scene->environment.sky;
                in.mapFileId = world_file;
                castlemist::exportgltf::sky::load_sky_textures(*dat, *tpl, in, /*approx=*/true, /*live=*/true);
                if (quit_look()) return;
                std::vector<std::string> warnings;
                const std::shared_ptr<const rn::WorldSkyLive> live = rn::make_world_sky_live(in, warnings);
                auto modes = std::make_shared<std::vector<rn::WorldSkyImage>>(rn::bake_world_sky_live(in, kSkyWidth, warnings, live.get()));
                draw_later([this, modes, live] {
                    if (view.game()) view.game()->set_sky(*modes, live);
                });
            } catch (...) {   // no sky: a plain background
            }
        });
    }
    std::atomic<size_t> done{0};
    for (const uint32_t mi : order)
        tasks.push_back([&, mi] {
            rn::WorldGameLoad out;
            out.model = mi;
            Textures t;
            try {
                std::vector<std::pair<uint32_t, wd::BlitSlots>> files;
                out.game = game_materials(*dat, scene->models[mi].fileId, scene->models[mi].permutation, shine, files);
                for (const auto& [own, slots] : files)
                    for (uint32_t id : files_of(mi, slots, own))
                        if (!quit_look() && claim(id)) t.push_back(decode_map(id));
            } catch (...) {
                out.game.reset();
            }
            give(std::move(t));
            draw_later([this, out] {
                if (view.game()) view.game()->add_game_materials({out});
                building = true;
            });
            const size_t n = ++done;
            if (n % 10 == 0 || n == order.size()) {
                say(n, order.size());
                post([](CinematicPlayer& p) { ++p.state_.content; });
            }
        });
    std::atomic<size_t> next{0};
    cine_share_work([&] {
        for (size_t i = next++; i < tasks.size() && !quit_look(); i = next++) tasks[i]();
    });
    draw_later([this] {
        building = true;
        tell_note();
        post([](CinematicPlayer& p) { p.look_done(); });
    });
}

// ----------------------------------------------------------------- the player --

void CinematicPlayer::set_look(rn::WorldShading look) {
    look_ = state_.look = look;
    if (scene_) {
        scene_->look = look;
        state_.look_ready = !rn::world_shading_uses_game(look) || scene_->game_ready;
        ++state_.content;
        // While the scene itself still loads, its end starts this.
        if (!state_.loading) start_look();
    }
    if (env_.changed) env_.changed();
}

/// Loads what the look needs, unless that is there or on its way.
void CinematicPlayer::start_look() {
    if (!scene_ || !state_.ready || look_started_ || !rn::world_shading_uses_game(look_)) return;
    look_started_ = true;
    look_broken_ = false;
    scene_->enough_look = false;
    state_.loading = true;
    state_.look_note.clear();
    if (!start(scene_, &Scene::load_look)) look_failed("Windows gave no thread for it.");
}

void CinematicPlayer::look_loaded() {
    state_.look_ready = true;
    ++state_.content;
}

void CinematicPlayer::look_done() {
    state_.loading = false;
    state_.phase.clear();
    ++state_.content;
    if (!scene_->enough_look || look_broken_) return;
    look_started_ = false;   // stopped: picked again, it goes on
    if (rn::world_shading_uses_game(look_) && !state_.look_ready) state_.look_note = "The loading was stopped. Pick the look again to go on.";
}

void CinematicPlayer::look_failed(const std::string& why) {
    look_broken_ = true;
    state_.loading = false;
    state_.phase.clear();
    state_.look_ready = !rn::world_shading_uses_game(look_);
    state_.look_note = why + " Materials shows instead.";
}

} // namespace castlemist::ui::shell
