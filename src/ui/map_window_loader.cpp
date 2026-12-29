/// @file
/// @brief The Map window's worker threads (see detail/map_window_loader.h).

#include "detail/map_window_loader.h"
#include "detail/app_state.h"

#include <cmath>
#include <limits>
#include <algorithm>
#include <chrono>
#include <exception>
#include <stdexcept>
#include <thread>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/zone_tint.h"

namespace castlemist::ui {

namespace {

std::atomic<uint64_t> g_gen{0};

/// Map window threads still running (MapWinLiveThread, mapwin_wait_workers).
std::atomic<int> g_live{0};

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point t0) {
    return std::chrono::duration<double>(Clock::now() - t0).count();
}

/// @brief Hands @p payload to the window, or frees it: when the generation
///        has moved on, the window is gone, or the post fails.
template <class T>
void post(HWND wnd, UINT msg, uint64_t gen, std::unique_ptr<T> payload) {
    if (g_gen.load() != gen || !IsWindow(wnd)) return;
    if (PostMessageW(wnd, msg, 0, reinterpret_cast<LPARAM>(payload.get()))) payload.release();
}

bool cancelled(uint64_t gen) { return g_gen.load() != gen; }

constexpr size_t kBatch = 32;
constexpr auto kInterval = std::chrono::milliseconds(250);

/// @brief Decodes @p fileId once for the window's texture cache (capped at
///        WorldMaterialSettings::maxTextureSize). A failed decode is still
///        returned (empty mips) so the view counts it. Never throws past
///        allocation of the result.
std::shared_ptr<const CappedTexture> decode_for_cache(Gw2Dat& dat, uint32_t fileId,
                                                      int maxSize = castlemist::render::WorldMaterialSettings{}.maxTextureSize) {
    auto t = std::make_shared<CappedTexture>();
    decode_texture_capped(dat, fileId, maxSize, *t);
    return t;
}

} // namespace

MapWinLiveThread::MapWinLiveThread() { ++g_live; }
MapWinLiveThread::~MapWinLiveThread() { --g_live; }

uint64_t mapwin_generation() { return g_gen.load(); }
uint64_t mapwin_next_generation() { return ++g_gen; }

int mapwin_pool_size(unsigned hw) {
    // Every worker shares the one parsed dat (mapwin_start_models), so the
    // thread count no longer multiplies the ~50-70 MB MFT index. Loading
    // still scales past 8 threads (1151420: 68 s with 31 workers, 114 s
    // with 8), so no cap.
    return std::max(1, static_cast<int>(hw) - 1);
}

void mapwin_free_payload(UINT msg, LPARAM lparam) {
    switch (msg) {
    case WM_APP_MAPWIN_WORLD: delete reinterpret_cast<MapWinWorldMsg*>(lparam); break;
    case WM_APP_MAPWIN_COLLISION: delete reinterpret_cast<MapWinCollisionMsg*>(lparam); break;
    case WM_APP_MAPWIN_MODELS: delete reinterpret_cast<MapWinModelsMsg*>(lparam); break;
    case WM_APP_MAPWIN_TEXTURES: delete reinterpret_cast<MapWinTexturesMsg*>(lparam); break;
    case WM_APP_MAPWIN_SKY: delete reinterpret_cast<MapWinSkyMsg*>(lparam); break;
    case WM_APP_MAPWIN_SHADER: delete reinterpret_cast<MapWinShaderMsg*>(lparam); break;
    case WM_APP_MAPWIN_EFFECTS: delete reinterpret_cast<MapWinEffectsMsg*>(lparam); break;
    default: break;
    }
}

bool mapwin_wait_workers(int ms) {
    const auto until = Clock::now() + std::chrono::milliseconds(ms);
    while (g_live.load() > 0) {
        if (Clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

// Every thread body below is wrapped in catch (...): nothing may reach
// std::terminate from a detached worker, allocation failures included.

void mapwin_start_world(HWND wnd, uint64_t gen, std::string datPath, uint32_t mapFileId,
                        std::shared_ptr<const castlemist::world::HomesteadPlan> homestead) {
    std::thread([wnd, gen, datPath = std::move(datPath), mapFileId, homestead = std::move(homestead)]() {
        MapWinLiveThread live;
        try {
            auto r = std::make_unique<MapWinWorldMsg>();
            r->gen = gen;
            const auto t0 = Clock::now();
            try {
                auto tpl = castlemist::tpl::get_or_auto_load();
                if (!tpl)
                    throw std::runtime_error("no struct template (gw2_packfile.json) found; File > Load Struct JSON...");
                auto dat = std::make_shared<Gw2Dat>();
                load_dat_file(*dat, datPath);
                if (cancelled(gen)) return;
                auto scene = std::make_shared<castlemist::world::WorldScene>(
                    castlemist::world::load_world(*dat, mapFileId, *tpl));
                if (cancelled(gen)) return;
                if (homestead) r->homestead = castlemist::world::place_homestead(*homestead, *scene);
                // The foliage grid here too, so the UI thread's set_world only takes it over.
                const auto g0 = Clock::now();
                r->foliage = std::make_unique<castlemist::render::FoliageGrid>(
                    castlemist::render::build_foliage_grid(*scene));
                r->foliageSeconds = seconds_since(g0);
                r->groundDecals = std::make_unique<std::vector<castlemist::render::DecalPart>>(
                    castlemist::render::terrain_decal_parts(*scene));
                r->scene = std::move(scene);
                r->dat = std::move(dat);   // handed on to the model pool, read-only from here
            } catch (const std::exception& e) {
                r->error = e.what();
            } catch (...) {
                r->error = "unknown error";
            }
            r->seconds = seconds_since(t0);
            post(wnd, WM_APP_MAPWIN_WORLD, gen, std::move(r));
        } catch (...) {
            // Out of memory before anything could be posted: the window stays
            // at "Loading map..." (and a headless run times out).
        }
    }).detach();
}

void mapwin_start_collision(HWND wnd, uint64_t gen, std::shared_ptr<const castlemist::world::WorldScene> scene) {
    std::thread([wnd, gen, scene = std::move(scene)]() {
        MapWinLiveThread live;
        try {
            if (cancelled(gen)) return;
            const auto t0 = Clock::now();
            auto r = std::make_unique<MapWinCollisionMsg>();
            r->gen = gen;
            try {
                r->index = std::make_shared<castlemist::world::CollisionIndex>(
                    castlemist::world::CollisionIndex::build(*scene, /*includeTerrain=*/true));
            } catch (const std::exception& e) {
                r->error = e.what();
            } catch (...) {
                r->error = "unknown error";
            }
            r->seconds = seconds_since(t0);
            post(wnd, WM_APP_MAPWIN_COLLISION, gen, std::move(r));
        } catch (...) {
        }
    }).detach();
}

void mapwin_start_terrain_textures(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                                   std::shared_ptr<const castlemist::world::WorldScene> scene,
                                   std::shared_ptr<MapWinTextureClaims> claims) {
    std::thread([wnd, gen, dat = std::move(dat), scene = std::move(scene), claims = std::move(claims)]() {
        MapWinLiveThread live;
        try {
            std::vector<uint32_t> ids =
                (scene && dat) ? castlemist::render::world_texture_ids(*scene, castlemist::render::WorldMaterialSettings{})
                               : std::vector<uint32_t>{};
            if (scene && dat)
                for (uint32_t id : castlemist::render::decal_texture_ids(*scene)) ids.push_back(id);
            auto batch = std::make_unique<MapWinTexturesMsg>();
            batch->gen = gen;
            size_t bytes = 0;
            auto lastPost = Clock::now();
            for (uint32_t id : ids) {
                if (cancelled(gen)) break;
                if (!claims || !claims->claim(id)) continue;
                auto t = decode_for_cache(*dat, id);
                bytes += t->bytes();
                batch->textures.push_back(std::move(t));
                if (batch->textures.size() >= kBatch || bytes >= kMapWinBatchTextureBytes ||
                    Clock::now() - lastPost >= kInterval) {
                    post(wnd, WM_APP_MAPWIN_TEXTURES, gen, std::move(batch));
                    batch = std::make_unique<MapWinTexturesMsg>();
                    batch->gen = gen;
                    bytes = 0;
                    lastPost = Clock::now();
                }
            }
            batch->done = true;
            post(wnd, WM_APP_MAPWIN_TEXTURES, gen, std::move(batch));
        } catch (...) {
            try {
                auto done = std::make_unique<MapWinTexturesMsg>();
                done->gen = gen;
                done->done = true;
                post(wnd, WM_APP_MAPWIN_TEXTURES, gen, std::move(done));
            } catch (...) {
            }
        }
    }).detach();
}

void mapwin_start_sky(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                      std::shared_ptr<const castlemist::world::WorldScene> scene, uint32_t mapFileId) {
    std::thread([wnd, gen, dat = std::move(dat), scene = std::move(scene), mapFileId]() {
        MapWinLiveThread live;
        try {
            auto r = std::make_unique<MapWinSkyMsg>();
            r->gen = gen;
            const auto t0 = Clock::now();
            try {
                auto tpl = castlemist::tpl::get_or_auto_load();
                if (!tpl) throw std::runtime_error("no struct template");
                if (!scene || !dat) throw std::runtime_error("no scene");
                castlemist::exportgltf::sky::SkyInputs in;
                in.sky = scene->environment.sky;
                in.mapFileId = mapFileId;
                if (cancelled(gen)) return;
                castlemist::exportgltf::sky::load_sky_textures(*dat, *tpl, in, /*approx=*/true);
                if (cancelled(gen)) return;
                r->warnings = in.decodeWarnings;
                r->modes = castlemist::render::bake_world_sky(in, kMapWinSkyWidth, r->warnings);
                if (cancelled(gen)) return;
                r->approxWarnings = in.decodeWarnings;
                r->approxModes = castlemist::render::bake_world_sky(in, kMapWinSkyWidth, r->approxWarnings, true);
            } catch (const std::exception& e) {
                r->warnings.push_back(std::string("sky: not baked: ") + e.what());
            }
            r->seconds = seconds_since(t0);
            post(wnd, WM_APP_MAPWIN_SKY, gen, std::move(r));
        } catch (...) {
        }
    }).detach();
}

void mapwin_start_terrain_game(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                               std::shared_ptr<const castlemist::world::WorldScene> scene,
                               std::shared_ptr<MapWinTextureClaims> claims) {
    std::thread([wnd, gen, dat, scene, claims]() {
        MapWinLiveThread live;
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        try {
            auto r = std::make_unique<MapWinShaderMsg>();
            r->gen = gen;
            for (const auto& [amat, positions] : castlemist::render::world_terrain_amats(*scene)) {
                if (cancelled(gen)) return;
                castlemist::render::WorldTerrainGameLoad l;
                l.amatFileId = amat;
                try {
                    l.game = trace_terrain_game_material(*dat, amat, positions);
                } catch (...) {
                    l.game.reset();   // counted as failed
                }
                r->terrain.push_back(std::move(l));
            }
            // The water preset's game material (In-game water, map-game-look-plan.md §7).
            if (const auto* w = castlemist::render::world_water_preset(*scene)) {
                castlemist::render::WorldWaterGameLoad l;
                l.amatFileId = w->materialFileId;
                try {
                    l.game = trace_water_game_material(*dat, w->materialFileId, w->textureFileIds.size(),
                                                       w->constantTokens, w->constantValues);
                } catch (...) {
                    l.game.reset();   // the water keeps the Materials preset water
                }
                r->water.push_back(std::move(l));
                for (uint32_t id : castlemist::render::world_water_game_texture_ids(*scene)) {
                    if (cancelled(gen)) return;
                    if (!claims || !claims->claim(id)) continue;
                    r->textures.push_back(decode_for_cache(*dat, id));
                }
            }
            // The positional textures the Materials terrain did not decode
            // (posted with the traces: the chunks build once both are in).
            for (uint32_t id : castlemist::render::world_terrain_game_texture_ids(*scene)) {
                if (cancelled(gen)) return;
                if (!claims || !claims->claim(id)) continue;
                r->textures.push_back(decode_for_cache(*dat, id));
            }
            r->terrainDone = true;
            post(wnd, WM_APP_MAPWIN_SHADER, gen, std::move(r));
        } catch (...) {
            try {   // still tell the window the thread ended
                auto done = std::make_unique<MapWinShaderMsg>();
                done->gen = gen;
                done->terrainDone = true;
                post(wnd, WM_APP_MAPWIN_SHADER, gen, std::move(done));
            } catch (...) {
            }
        }
    }).detach();
}

int mapwin_shader_pool_size(unsigned hw) { return std::max(1, (static_cast<int>(hw) - 1) / 2); }

int mapwin_start_shader_models(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat,
                               std::shared_ptr<MapWinModelQueue> queue, std::shared_ptr<MapWinTextureClaims> claims) {
    // As mapwin_start_models, but each model is traced for its game shaders
    // (wantGame) and only what WorldView::add_game_materials reads is kept:
    // the window's model pool already delivered the geometry.
    const int workers = mapwin_shader_pool_size(std::thread::hardware_concurrency());
    for (int w = 0; w < workers; ++w) {
        std::thread([wnd, gen, dat, queue, claims]() {
            MapWinLiveThread live;
            // Below normal: with the model pool still loading, these threads
            // oversubscribe the cores, and the UI thread's uploads (add_models,
            // add_textures) were preempted into 30-70 ms stalls (Spirit Vale).
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            try {
                const castlemist::world::WorldScene& scene = *queue->scene;
                auto batch = std::make_unique<MapWinShaderMsg>();
                batch->gen = gen;
                size_t texBytes = 0;
                auto lastPost = Clock::now();
                uint32_t mi = 0;
                while (!cancelled(gen) && queue->queue.pop(mi)) {
                    castlemist::render::WorldGameLoad out;
                    out.model = mi;
                    if (mi < scene.models.size()) {
                        try {
                            std::shared_ptr<ModelPreview> m = load_model_by_fileid(
                                *dat, scene.models[mi].fileId,
                                [&] {
                                    ModelLoadOptions o{/*wantGame=*/true, /*decodeTextures=*/false};
                                    o.permutation = scene.models[mi].permutation;
                                    return o;
                                }());
                            if (m) {
                                auto slim = std::make_shared<ModelPreview>();
                                slim->gameMaterials = std::move(m->gameMaterials);
                                slim->textures = std::move(m->textures);
                                // Only each material's slot and texTransforms: WorldGamePass::build_mat
                                // plans the UV scroll from them (game_uv_scrolls).
                                for (const ModelMaterialCPU& mat : m->materials) {
                                    if (mat.texTransforms.empty()) continue;
                                    ModelMaterialCPU keep;
                                    keep.index = mat.index;
                                    keep.texTransforms = mat.texTransforms;
                                    slim->materials.push_back(std::move(keep));
                                }
                                for (const GameMaterial& gm : slim->gameMaterials) {
                                    const auto src = std::find_if(m->materials.begin(), m->materials.end(),
                                                                  [&](const ModelMaterialCPU& x) { return x.index == gm.index; });
                                    const castlemist::world::BlitSlots none;
                                    const castlemist::world::BlitSlots& slots =
                                        src == m->materials.end() ? none : src->blitSlots;
                                    for (const GameSamplerCPU& smp : gm.samplers) {
                                        if (smp.global != 0 || smp.gameTex < 0 ||
                                            static_cast<size_t>(smp.gameTex) >= slim->textures.size())
                                            continue;
                                        const uint32_t own = slim->textures[static_cast<size_t>(smp.gameTex)].fileId;
                                        for (uint32_t id : queue->files_of(mi, slots, own)) {
                                            if (!claims || !claims->claim(id)) continue;
                                            auto t = decode_for_cache(*dat, id);
                                            texBytes += t->bytes();
                                            batch->textures.push_back(std::move(t));
                                        }
                                    }
                                }
                                out.game = std::move(slim);
                            }
                        } catch (...) {
                            out.game.reset();   // counted as failed
                        }
                    }
                    batch->batch.push_back(std::move(out));
                    if (batch->batch.size() >= kBatch || texBytes >= kMapWinBatchTextureBytes ||
                        Clock::now() - lastPost >= kInterval) {
                        post(wnd, WM_APP_MAPWIN_SHADER, gen, std::move(batch));
                        batch = std::make_unique<MapWinShaderMsg>();
                        batch->gen = gen;
                        texBytes = 0;
                        lastPost = Clock::now();
                    }
                }
                batch->workerDone = true;
                post(wnd, WM_APP_MAPWIN_SHADER, gen, std::move(batch));
            } catch (...) {
                try {
                    auto done = std::make_unique<MapWinShaderMsg>();
                    done->gen = gen;
                    done->workerDone = true;
                    post(wnd, WM_APP_MAPWIN_SHADER, gen, std::move(done));
                } catch (...) {
                }
            }
        }).detach();
    }
    return workers;
}

void MapWinEffectQueue::add(uint32_t model) {
    Entry e{model, {}, {}};
    for (const castlemist::world::PropInstance& p : scene->props)
        if (p.model == model) {
            e.at.push_back({p.world[12], p.world[13], p.world[14]});
            e.sequences.push_back(p.animSequence);
        }
    for (const castlemist::world::ZoneInstance& z : scene->zones.instances)
        if (z.model == model) e.at.push_back({z.world[12], z.world[13], z.world[14]});
    e.sequences.resize(e.at.size());
    std::lock_guard<std::mutex> lock(m_);
    waiting_.push_back(std::move(e));
    cv_.notify_one();
}

void MapWinEffectQueue::pause(bool on) {
    std::lock_guard<std::mutex> lock(m_);
    paused_ = on;
    cv_.notify_all();
}

void MapWinEffectQueue::look(const float eye[3]) {
    std::lock_guard<std::mutex> lock(m_);
    std::copy_n(eye, 3, eye_);
}

bool MapWinEffectQueue::pop(uint32_t& model, std::vector<uint64_t>& sequences, const std::function<bool()>& stop) {
    std::unique_lock<std::mutex> lock(m_);
    while (waiting_.empty() || paused_) {
        if (stop()) return false;
        cv_.wait_for(lock, std::chrono::milliseconds(250));
    }
    if (stop()) return false;
    size_t best = 0;
    float bestD = std::numeric_limits<float>::max();
    for (size_t i = 0; i < waiting_.size(); ++i)
        for (const auto& p : waiting_[i].at) {
            const float d = std::hypot(p[0] - eye_[0], p[1] - eye_[1], p[2] - eye_[2]);
            if (d < bestD) { bestD = d; best = i; }
        }
    model = waiting_[best].model;
    sequences = std::move(waiting_[best].sequences);
    waiting_.erase(waiting_.begin() + static_cast<std::ptrdiff_t>(best));
    return true;
}

void mapwin_start_effects(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<MapWinEffectQueue> queue,
                          std::shared_ptr<MapWinTextureClaims> claims) {
    const unsigned workers = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
    for (unsigned w = 0; w < workers; ++w) {
        std::thread([wnd, gen, dat, queue, claims, w]() {
            MapWinLiveThread live;
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            if (w == 0) {   // the rain's and snow's pictures first
                auto msg = std::make_unique<MapWinEffectsMsg>();
                msg->gen = gen;
                msg->weather = true;
                try {
                    for (uint32_t id : castlemist::render::world_weather_texture_ids(*queue->scene))
                        if (claims->claim(id)) msg->textures.push_back(decode_for_cache(*dat, id));
                } catch (const std::exception&) {
                }
                post(wnd, WM_APP_MAPWIN_EFFECTS, gen, std::move(msg));
            }
            try {
                uint32_t mi = 0;
                std::vector<uint64_t> sequences;
                while (queue->pop(mi, sequences, [gen] { return cancelled(gen); })) {
                    auto msg = std::make_unique<MapWinEffectsMsg>();
                    msg->gen = gen;
                    castlemist::render::WorldEffectLoad out;
                    out.model = mi;
                    try {
                        ModelLoadOptions opts{/*wantGame=*/true, /*decodeTextures=*/false};
                        opts.permutation = queue->scene->models[mi].permutation;
                        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(*dat, queue->scene->models[mi].fileId, opts);
                        if (m) out.fx = castlemist::render::prepare_world_effects(*m, sequences.size(), sequences);
                        if (out.fx)
                            for (uint32_t id : castlemist::render::world_effect_texture_ids(*m))
                                if (claims->claim(id)) msg->textures.push_back(decode_for_cache(*dat, id));
                    } catch (const std::exception&) {
                        out.fx.reset();   // shows nothing
                    }
                    msg->batch.push_back(std::move(out));
                    post(wnd, WM_APP_MAPWIN_EFFECTS, gen, std::move(msg));
                }
            } catch (...) {
            }
        }).detach();
    }
}

void MapWinSharpQueue::want(const std::vector<uint32_t>& ids) {
    std::lock_guard<std::mutex> lock(m_);
    want_.clear();
    for (uint32_t id : ids)
        if (!busy_.count(id)) want_.push_back(id);
    cv_.notify_all();
}

bool MapWinSharpQueue::pop(uint32_t& id, const std::function<bool()>& stop) {
    std::unique_lock<std::mutex> lock(m_);
    while (want_.empty()) {
        if (stop()) return false;
        cv_.wait_for(lock, std::chrono::milliseconds(250));
    }
    if (stop()) return false;
    id = want_.front();
    want_.erase(want_.begin());
    busy_.insert(id);
    return true;
}

void MapWinSharpQueue::done(std::shared_ptr<const CappedTexture> t) {
    std::lock_guard<std::mutex> lock(m_);
    done_.push_back(std::move(t));
}

std::vector<std::shared_ptr<const CappedTexture>> MapWinSharpQueue::take(size_t bytes) {
    std::lock_guard<std::mutex> lock(m_);
    size_t n = 0;
    for (size_t sum = 0; n < done_.size() && (n == 0 || sum + done_[n]->bytes() <= bytes); ++n) {
        sum += done_[n]->bytes();
        busy_.erase(done_[n]->fileId);
    }
    const auto end = done_.begin() + static_cast<std::ptrdiff_t>(n);
    std::vector<std::shared_ptr<const CappedTexture>> out(done_.begin(), end);
    done_.erase(done_.begin(), end);
    return out;
}

bool MapWinSharpQueue::idle() {
    std::lock_guard<std::mutex> lock(m_);
    return want_.empty() && busy_.empty();
}

void mapwin_start_sharp(uint64_t gen, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<MapWinSharpQueue> queue) {
    const unsigned workers = std::clamp(std::thread::hardware_concurrency() / 4, 1u, 4u);
    for (unsigned w = 0; w < workers; ++w) {
        std::thread([gen, dat, queue]() {
            MapWinLiveThread live;
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            try {
                uint32_t id = 0;
                while (queue->pop(id, [gen] { return cancelled(gen); })) {
                    auto t = std::make_shared<CappedTexture>();
                    decode_texture_capped(*dat, id, castlemist::render::WorldMaterialSettings{}.sharpTextureSize, *t, /*full=*/true);
                    queue->done(std::move(t));
                }
            } catch (...) {
            }
        }).detach();
    }
}

int mapwin_start_models(HWND wnd, uint64_t gen, std::shared_ptr<Gw2Dat> dat, std::shared_ptr<MapWinModelQueue> queue,
                        std::shared_ptr<MapWinTextureClaims> claims) {
    // One parsed dat for every worker (read-only lookups), the unique models
    // loaded in parallel:
    // load_dat_file closes the dat's own stream, read_entry_bytes opens a
    // file handle per read, and the lookups load_model_by_fileid makes
    // (get_by_base_id, get_by_file_id, the texture pair resolution) only read
    // the MFT tables. The template is shared behind tpl's mutex; the only
    // mutable static on the texture path is the atomic full-res flag.
    // Workers hold the shared_ptrs, so the dat and the queue (and its scene)
    // outlive the window while any of them still runs.
    const int workers = mapwin_pool_size(std::thread::hardware_concurrency());
    // Each material file's blend state, read once for the whole map.
    const auto blendWords = std::make_shared<MaterialBlendWords>();
    for (int w = 0; w < workers; ++w) {
        std::thread([wnd, gen, dat, queue, claims, blendWords]() {
            MapWinLiveThread live;
            try {
                const castlemist::world::WorldScene& scene = *queue->scene;
                auto batch = std::make_unique<MapWinModelsMsg>();
                batch->gen = gen;
                size_t texBytes = 0;
                auto lastPost = Clock::now();
                uint32_t mi = 0;
                std::vector<uint32_t> layers;   // the materials' other colour textures: after the models
                // pop() takes the model nearest the camera as of the window's
                // last reorder(): the order follows the camera as it moves.
                while (!cancelled(gen) && queue->queue.pop(mi)) {
                    castlemist::render::WorldModelLoad out;
                    out.model = mi;
                    if (mi < scene.models.size()) {
                        try {
                            // Geometry and header-only textures: the texture
                            // cache decodes each one once, capped, later.
                            ModelLoadOptions opts{/*wantGame=*/false, /*decodeTextures=*/false};
                            opts.blendWords = blendWords.get();
                            opts.permutation = scene.models[mi].permutation;
                            std::shared_ptr<ModelPreview> m =
                                load_model_by_fileid(*dat, scene.models[mi].fileId, opts);
                            if (m) {
                                castlemist::exportgltf::append_cloth_meshes(*m);
                                castlemist::exportgltf::keep_placed_parts(*m, queue->clips_of(mi));
                                for (uint64_t seq : queue->clips_of(mi))
                                    if (auto h = castlemist::exportgltf::placed_hidden_parts(*m, seq); !h.empty())
                                        out.hidden.emplace(seq, std::move(h));
                                // Skinning only for a model some instance animates
                                // with a clip it really has; the others drop their
                                // clips so a big map's previews stay small. The
                                // textures stay: they are headers now, and the
                                // materials index them.
                                bool withSkin = false;
                                if (mi < queue->sequencesOf.size())
                                    for (uint64_t seq : queue->sequencesOf[mi])
                                        if (castlemist::world::resolve_prop_clip(m->animClipTokens, seq) >= 0)
                                            withSkin = true;
                                if (!withSkin) {
                                    m->animClips.clear();
                                    m->animClips.shrink_to_fit();
                                    m->animClipTokens.clear();
                                    m->animClipTokens.shrink_to_fit();
                                    m->animClipMoveSpeed.clear();
                                    m->animClipMoveSpeed.shrink_to_fit();
                                }
                                // The CPU prep (flatten, AO, MatVtx, ranges) runs
                                // here, so the window's add_models only uploads.
                                auto prep = castlemist::render::prepare_world_model_shared(*m, withSkin);
                                // Each diffuse texture once across the pool
                                // (and the terrain thread): the first worker
                                // to claim its fileId decodes it.
                                for (const ModelMaterialCPU& mat : m->materials) {
                                    uint8_t uv = 0;
                                    const int tex = castlemist::render::drawn_texture(mat, uv);
                                    if (tex < 0 || uv > 1 || static_cast<size_t>(tex) >= m->textures.size()) continue;
                                    const uint32_t own = m->textures[static_cast<size_t>(tex)].fileId;
                                    for (uint32_t id : queue->files_of(mi, mat.blitSlots, own)) {
                                        if (!claims || !claims->claim(id)) continue;
                                        auto t = decode_for_cache(*dat, id);
                                        texBytes += t->bytes();
                                        batch->textures.push_back(std::move(t));
                                    }
                                    for (uint32_t file : castlemist::render::layer_files(*m, mat))
                                        for (uint32_t id : queue->files_of(mi, mat.blitSlots, file)) layers.push_back(id);
                                }
                                out.decals = castlemist::render::model_decal_parts(scene, mi, *m);
                                out.tinted = castlemist::world::zone_model_materials(scene, mi, *m);
                                out.preview = std::move(m);
                                out.prep = std::move(prep);
                            }
                        } catch (...) {
                            // counted as failed (null preview / prep)
                            out.preview.reset();
                            out.prep.reset();
                        }
                    }
                    batch->batch.push_back(std::move(out));
                    if (batch->batch.size() >= kBatch || texBytes >= kMapWinBatchTextureBytes ||
                        Clock::now() - lastPost >= kInterval) {
                        post(wnd, WM_APP_MAPWIN_MODELS, gen, std::move(batch));
                        batch = std::make_unique<MapWinModelsMsg>();
                        batch->gen = gen;
                        texBytes = 0;
                        lastPost = Clock::now();
                    }
                }
                for (uint32_t id : layers) {
                    if (cancelled(gen)) break;
                    if (!claims || !claims->claim(id)) continue;
                    // Small: near the camera WorldView::sharpen has them drawn at full size.
                    auto t = decode_for_cache(*dat, id, castlemist::render::WorldMaterialSettings{}.layerTextureSize);
                    texBytes += t->bytes();
                    batch->textures.push_back(std::move(t));
                    if (texBytes < kMapWinBatchTextureBytes && Clock::now() - lastPost < kInterval) continue;
                    post(wnd, WM_APP_MAPWIN_MODELS, gen, std::move(batch));
                    batch = std::make_unique<MapWinModelsMsg>();
                    batch->gen = gen;
                    texBytes = 0;
                    lastPost = Clock::now();
                }
                batch->workerDone = true;
                post(wnd, WM_APP_MAPWIN_MODELS, gen, std::move(batch));
            } catch (...) {
                // Still tell the window this worker is done, if anything can be allocated.
                try {
                    auto done = std::make_unique<MapWinModelsMsg>();
                    done->gen = gen;
                    done->workerDone = true;
                    post(wnd, WM_APP_MAPWIN_MODELS, gen, std::move(done));
                } catch (...) {
                }
            }
        }).detach();
    }
    return workers;
}

} // namespace castlemist::ui
