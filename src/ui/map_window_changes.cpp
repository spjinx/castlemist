/// @file
/// @brief The Map window's layer "What changed" (detail/map_window_changes.h).

#include "detail/map_window_changes.h"

#include "castlemist/db/index_db.h"
#include "castlemist/db/map_note_store.h"
#include "castlemist/db/whats_new.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/old_file.h"
#include "castlemist/format/map_markers.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/map_markers.h"
#include "castlemist/world/map_notes.h"
#include "castlemist/world/props.h"
#include "castlemist/world/terrain.h"
#include "detail/map_notes_job.h"
#include "detail/map_window_loader.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <stdexcept>
#include <thread>

namespace castlemist::ui {
namespace cw = castlemist::world;
namespace cr = castlemist::render;
using What = cw::MapChange::What;
using How = cw::MapChange::How;

namespace {

constexpr float kSolid = 0.38f, kSolidChosen = 0.8f, kSolidGround = 0.45f;
constexpr float kNoReach = 60;                // a prop whose size nobody knows, as in map_changes.cpp
constexpr size_t kGoneModels = 500;           // different ones that are loaded; the rest are boxes
constexpr float kOverGround = 5;              // inches the painted squares lie over the land

std::array<float, 3> rgb(uint32_t c) {
    return {static_cast<float>(c >> 16 & 255) / 255, static_cast<float>(c >> 8 & 255) / 255, static_cast<float>(c & 255) / 255};
}

constexpr uint32_t kNew = 0x2FD14B, kGone = 0xF0322B, kOther = 0xFFC21A, kHigher = 0xFF8A1F, kLower = 0x3D8BFF;

std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

/// The squares @p of the ground of @p changes for which @p take says yes, laid over the land.
std::shared_ptr<const cw::CollisionMesh> ground_mesh(const cw::MapChanges& changes, const cw::MapChange& c, const cw::Terrain& land, auto&& take) {
    const cw::NotedGround& g = changes.ground;
    auto m = std::make_shared<cw::CollisionMesh>();
    // Fine enough to follow the land, but a whole new land is no reason for millions of triangles.
    const int n = c.squares.size() > 4000 ? 1 : std::clamp(static_cast<int>(std::lround(g.side / 96)), 1, 6);
    for (const uint32_t i : c.squares) {
        if (i >= g.z.size() || !take(g.z[i])) continue;
        const float x0 = g.west + static_cast<float>(static_cast<int>(i) % g.nx) * g.side, y0 = g.north - static_cast<float>(static_cast<int>(i) / g.nx) * g.side;
        const auto first = static_cast<uint32_t>(m->verts.size() / 3);
        for (int y = 0; y <= n; ++y)
            for (int x = 0; x <= n; ++x) {
                const float px = x0 + g.side * static_cast<float>(x) / static_cast<float>(n), py = y0 - g.side * static_cast<float>(y) / static_cast<float>(n);
                bool on = false;
                const float z = cw::terrain_height_at(land, px, py, &on);
                m->verts.insert(m->verts.end(), {px, py, (on && std::isfinite(z) ? z : c.at[2]) - kOverGround});
            }
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const uint32_t a = first + static_cast<uint32_t>(y * (n + 1) + x), b = a + static_cast<uint32_t>(n) + 1;
                m->indices.insert(m->indices.end(), {a, a + 1, b, a + 1, b + 1, b});
            }
    }
    return m->indices.empty() ? nullptr : m;
}

} // namespace

uint32_t change_color(const cw::MapChange& c) {
    switch (c.how) {
    case How::New: return kNew;
    case How::Gone: return kGone;
    case How::Raised: return kHigher;
    case How::Lowered: return kLower;
    default: return kOther;
    }
}

MapChangeShapes change_shapes(const cw::MapChanges& changes, const cw::WorldScene& scene, bool before_shown,
                              const std::function<std::shared_ptr<const cr::PreparedModel>(uint32_t)>& model) {
    MapChangeShapes out;
    std::map<uint32_t, std::shared_ptr<const cr::PreparedModel>> models;
    for (const cw::MapChange& c : changes.all) {
        const auto first = static_cast<uint32_t>(out.shapes.size());
        cr::WorldChangeShape s;
        s.color = rgb(change_color(c));
        s.solid = kSolid;
        if (c.what == What::Prop) {
            const bool in_scene = c.how != (before_shown ? How::New : How::Gone);
            const cw::NotedProp& p = before_shown == in_scene ? c.before : c.after;
            if (in_scene && p.prop < scene.props.size() &&
                std::hypot(scene.props[p.prop].pos[0] - p.pos[0], scene.props[p.prop].pos[1] - p.pos[1], scene.props[p.prop].pos[2] - p.pos[2]) < 1) {
                s.prop = static_cast<int>(p.prop);
            } else {
                const auto [it, fresh] = models.try_emplace(p.file_id);
                if (fresh && model) it->second = model(p.file_id);
                s.model = it->second;
                if (s.model) {
                    cw::client_world_matrix(p.pos.data(), p.turn.data(), p.size, s.world.data());
                } else {
                    // A box about as large, that stands on its place.
                    const float half = std::max(8.0f, (p.reach > 0 ? p.reach : kNoReach) / std::numbers::sqrt3_v<float>);
                    s.world = {half, 0, 0, 0, 0, half, 0, 0, 0, 0, half, 0, p.pos[0], p.pos[1], p.pos[2] - half, 1};
                }
            }
            out.shapes.push_back(s);
        } else if (c.what == What::Ground) {
            s.solid = kSolidGround;
            const auto add = [&](uint32_t color, auto&& take) {
                s.mesh = ground_mesh(changes, c, scene.terrain, take);
                s.color = rgb(color);
                if (s.mesh) out.shapes.push_back(s);
            };
            if (c.how == How::New || c.how == How::Gone) {
                add(change_color(c), [](float) { return true; });
            } else {
                add(kHigher, [](float up) { return up > 0; });
                add(kLower, [](float up) { return up < 0; });
            }
        }
        out.of.emplace_back(first, static_cast<uint32_t>(out.shapes.size()) - first);
    }
    return out;
}

cr::WorldMarkerSet change_signs(const cw::MapChanges& changes, const cw::Terrain& ground, int chosen) {
    cr::WorldMarkerSet set;
    cr::WorldMarker& words = set.markers.emplace_back();   // the lines belong to it: the look's chosen one is bright from everywhere
    words.near_too = true;
    if (chosen >= 0 && static_cast<size_t>(chosen) < changes.all.size()) {
        const cw::MapChange& c = changes.all[static_cast<size_t>(chosen)];
        std::copy(c.at.begin(), c.at.end(), words.pos);
        words.label = wide((c.name.empty() ? "" : c.name + ": ") + cw::change_words(c));
    }
    std::map<std::pair<uint32_t, bool>, size_t> line_of;
    const auto line = [&](uint32_t color, bool dot) -> cr::WorldMarkerLine& {
        const auto [it, fresh] = line_of.try_emplace({color, dot}, set.lines.size());
        if (fresh) {
            cr::WorldMarkerLine& l = set.lines.emplace_back();
            l.marker = 0;
            l.apart = true;
            l.width = dot ? 3.0f : 1.0f;
            const auto c = rgb(color);
            std::copy(c.begin(), c.end(), l.color);
        }
        return set.lines[it->second];
    };
    const auto on_land = [&](float x, float y, float other) {
        bool on = false;
        const float z = cw::terrain_height_at(ground, x, y, &on);
        return std::array<float, 3>{x, y, (on && std::isfinite(z) ? z : other) - 2 * kOverGround};
    };
    for (const cw::MapChange& c : changes.all) {
        const uint32_t color = change_color(c);
        if (c.how == How::Moved) {
            auto& way = line(color, false).points;
            way.insert(way.end(), {c.from, c.at});
            auto& ends = line(kGone, true).points;   // where it was
            ends.insert(ends.end(), {c.from, c.from});
        }
        if (c.what == What::Marker) {
            auto& dots = line(color, true).points;
            dots.insert(dots.end(), {c.at, c.at});
        }
        const bool sea = c.what == What::Water && c.kind == static_cast<uint8_t>(cw::NotedPart::Kind::Sea);
        if (sea || (c.what != What::Zone && c.what != What::Water && c.what != What::Plants)) continue;
        constexpr int kSides = 40;
        auto& ring = line(color, false).points;
        for (int i = 0; i < kSides; ++i)
            for (const int k : {i, i + 1}) {
                const float a = 2 * std::numbers::pi_v<float> * static_cast<float>(k) / kSides;
                ring.push_back(on_land(c.at[0] + std::cos(a) * c.reach, c.at[1] + std::sin(a) * c.reach, c.at[2]));
            }
    }
    return set;
}

// ------------------------------------------------------------- the worker --

namespace {

std::shared_ptr<Gw2Dat> open_dat(const std::string& path) {
    auto dat = std::make_shared<Gw2Dat>();
    load_dat_file(*dat, path);
    return dat;
}

/// What the notes of @p revision say is on map @p key, when they know it.
std::vector<cw::NotedMarker> markers_then(const db::MapNoteStore* notes, const std::string& revision, uint32_t key, bool& known) {
    known = false;
    if (!notes) return {};
    auto n = cw::noted_map(*notes, revision, key);
    known = n && n->markers_known;
    return known ? std::move(n->markers) : std::vector<cw::NotedMarker>{};
}

} // namespace

void MapWinChanges::compare(const Frame& f, const Env& env, const MapBefore& before, uint32_t file, bool before_shown, const std::atomic<bool>& stop,
                            Result& out) {
    const auto stopped = [&] { return stop.load(); };
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl) throw std::runtime_error("the file gw2_packfile.json is missing");
    const auto now_dat = before_shown ? open_dat(f.today) : f.dat;
    const uint32_t key = cw::lowest_file_id(*now_dat, file);
    std::string error;
    cw::MapsToNote index;
    std::unique_ptr<db::MapNoteStore> notes;
    if (!env.index.empty()) {
        const std::filesystem::path at(std::u8string(env.index.begin(), env.index.end()));
        // Without it the sizes of the props are guesses.
        while_index_stays(stop, [&] { index = cw::maps_to_note(at, env.revision, error); });
        notes = db::MapNoteStore::open_to_read(db::MapNoteStore::default_path(at), error);
    }
    if (stopped()) return;

    std::shared_ptr<Gw2Dat> old_dat;   // where the old map's own file is
    uint32_t old_file = file;
    if (!before.dat_path.empty()) {
        old_dat = before_shown ? f.dat : open_dat(before.dat_path);
    } else if (before.stand_in) {
        old_dat = now_dat;
        old_file = before.stand_in;
    } else {
        const auto was = notes ? notes->file(before.revision, key, error) : std::nullopt;
        if (!was) throw std::runtime_error(error.empty() ? "that version of the game did not have this map" : error);
        const uint32_t base = get_by_base_id(*now_dat, file);
        if (base && base <= now_dat->mft_data_list.size()) {
            const MftData& today = now_dat->mft_data_list[base - 1];
            if (today.offset != was->offset)
                out.old_entry = castlemist::extract::find_old_file(*now_dat, was->offset, was->stored, was->crc, today.compression_flag);
        }
        if (out.old_entry) {
            old_dat = before_shown ? f.dat : open_dat(f.today);
            // The row of the old map in place of today's: only old_dat has this copy of the rows.
            if (!before_shown) old_dat->mft_data_list.edit()[base - 1] = *out.old_entry;
        }
    }
    if (stopped()) return;
    const bool exact = old_dat != nullptr;
    cw::MapNote now = cw::map_as_it_is(*now_dat, *tpl, file, index.models, exact);
    if (stopped()) return;
    cw::MapNote was;
    if (exact) {
        // An older archive has other base ids: there the index says nothing about its models.
        was = cw::map_as_it_is(*old_dat, *tpl, old_file, before.dat_path.empty() ? index.models : decltype(index.models){}, true);
        out.can_show_before = !before.stand_in;
    } else if (auto n = cw::noted_map(*notes, before.revision, key)) {
        was = std::move(*n);
    } else {
        throw std::runtime_error("the notes about this map can not be read");
    }
    if (stopped()) return;

    // The markers are in the content packs, not in the map: from the notes when they have them.
    now.markers = markers_then(notes.get(), env.revision, key, now.markers_known);
    if (!before.revision.empty()) was.markers = markers_then(notes.get(), before.revision, key, was.markers_known);
    if (before.stand_in) was.markers = markers_then(notes.get(), env.revision, cw::lowest_file_id(*now_dat, old_file), was.markers_known);
    if (!before.dat_path.empty()) {
        const auto read = [&](Gw2Dat& dat, cw::MapNote& to, uint32_t map) {
            const auto all = cw::read_map_markers(dat, std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u), stopped);
            cw::note_markers(to, all, map);
        };
        if (!now.markers_known) read(*now_dat, now, file);
        if (now.markers_known && !stopped()) read(*old_dat, was, old_file);
    }
    if (stopped()) return;

    out.changes = cw::compare_with_models(was, old_dat.get(), now, *now_dat, *tpl, stopped);
    if (stopped()) return;
    // What the view does not have: gone things, or new ones while it shows the map as it was.
    Gw2Dat& other = before_shown ? *now_dat : old_dat ? *old_dat : *now_dat;
    size_t loaded = 0;
    out.shapes = change_shapes(out.changes, *f.scene, before_shown, [&](uint32_t id) -> std::shared_ptr<const cr::PreparedModel> {
        if (stopped() || !get_by_base_id(other, id) || ++loaded > kGoneModels) return nullptr;
        try {
            const auto m = load_model_by_fileid(other, id, ModelLoadOptions{/*wantGame=*/false, /*decodeTextures=*/false});
            return m && !m->meshes.empty() ? cr::prepare_world_model_shared(*m, false) : nullptr;
        } catch (const std::exception&) {
            return nullptr;
        }
    });
}

// ------------------------------------------------------------- the layer --

namespace {
/// Never the same twice, for any window.
uint64_t next_stamp() {
    static uint64_t n = 0;
    return ++n;
}
} // namespace

MapWinChanges::MapWinChanges(uint32_t map_file) : file_(map_file), stamp_(next_stamp()) {}
MapWinChanges::~MapWinChanges() { drop(); }

void MapWinChanges::drop() {
    if (work_) work_->stop = true;
    work_.reset();
    result_.reset();
    chosen_ = -1;
    told_ = false;
    stamp_ = next_stamp();
}

void MapWinChanges::show(bool on) {
    if (on == on_) return;
    on_ = on;
    if (on && choice_ < 0) read_ = false;   // there may be some by now
    told_ = false;
    stamp_ = next_stamp();
}

void MapWinChanges::pick(int choice) {
    if (choice == choice_ || choice < 0 || static_cast<size_t>(choice) >= choices_.size()) return;
    drop();
    choice_ = choice;
}

void MapWinChanges::pick(const MapBefore& before) {
    const auto at = std::ranges::find(choices_, before, &Choice::before);
    if (at != choices_.end()) return pick(static_cast<int>(at - choices_.begin()));
    Choice c;
    c.before = before;
    if (!before.dat_path.empty()) c.name = before.dat_path;
    else if (!before.revision.empty()) c.name = "An earlier game";
    else c.name = "Map " + std::to_string(before.stand_in);
    choices_.push_back(std::move(c));
    pick(static_cast<int>(choices_.size()) - 1);
}

void MapWinChanges::choose(int change) {
    const cw::MapChanges* c = changes();
    chosen_ = c && change >= 0 && static_cast<size_t>(change) < c->all.size() ? change : -1;
    told_ = false;
    stamp_ = next_stamp();
}

/// The versions the notes know. A choice made before (the window was opened for one) stays.
void MapWinChanges::read_choices(const Env& env) {
    read_ = true;
    stamp_ = next_stamp();
    const MapBefore wanted = before();
    std::vector<Choice> by_hand;
    for (Choice& c : choices_)
        if (c.before.revision.empty()) by_hand.push_back(std::move(c));
    choices_.clear();
    std::string error;
    int best = -1;
    if (!env.index.empty()) {
        const std::filesystem::path at(std::u8string(env.index.begin(), env.index.end()));
        if (const auto notes = db::MapNoteStore::open_to_read(db::MapNoteStore::default_path(at), error)) {
            auto versions = notes->versions(error);
            const auto today = std::ranges::find(versions, env.revision, &db::MapNoteStore::Version::revision);
            versions.erase(today, versions.end());
            for (size_t i = versions.size(); i-- > 0;)
                if (versions[i].complete) choices_.push_back({{versions[i].revision, "", 0}, "The game of " + db::utc_day(versions[i].seen_utc)});
        }
    }
    if (!choices_.empty()) best = 0;
    for (Choice& c : by_hand) choices_.push_back(std::move(c));
    if (wanted.any()) {
        const auto at = std::ranges::find(choices_, wanted, &Choice::before);
        best = at != choices_.end() ? static_cast<int>(at - choices_.begin()) : best;
    }
    choice_ = best;
    note_ = choice_ >= 0       ? ""
            : env.index.empty() ? "Open or build the index first (File menu). What a map was like before is kept beside it."
                                : "Castlemist has not seen an update of the game yet. After the next one, this shows what changed here.";
}

void MapWinChanges::start(const Frame& f, const Env& env) {
    note_.clear();
    stamp_ = next_stamp();
    work_ = std::make_shared<Work>();
    std::thread([work = work_, f, env, before = before(), file = file_, before_shown = before_shown_] {
        const MapWinLiveThread live;
        auto r = std::make_shared<Result>();
        try {
            compare(f, env, before, file, before_shown, work->stop, *r);
        } catch (const std::exception& e) {
            r->error = e.what();
        } catch (...) {
            r->error = "unknown error";
        }
        const std::scoped_lock lock(work->lock);
        work->result = std::move(r);
    }).detach();
}

void MapWinChanges::paint(const Frame& f) {
    told_ = true;
    scale_ = f.scale;
    cr::WorldMarkers& signs = f.view->change_signs();
    const cw::MapChanges* c = on_ ? changes() : nullptr;
    if (!c || c->all.empty()) {
        f.view->set_changes(nullptr);
        signs.set(nullptr);
        signs.show(false);
        return;
    }
    auto shapes = std::make_shared<std::vector<cr::WorldChangeShape>>(result_->shapes.shapes);
    if (chosen_ >= 0) {
        const auto [first, n] = result_->shapes.of[static_cast<size_t>(chosen_)];
        for (uint32_t i = first; i < first + n; ++i) (*shapes)[i].solid = kSolidChosen;
    }
    f.view->set_changes(std::move(shapes));
    signs.set(std::make_shared<cr::WorldMarkerSet>(change_signs(*c, f.scene->terrain, chosen_)));
    cr::WorldMarkerLook look;
    look.chosen = 0;
    look.scale = f.scale;
    signs.set_look(look);
    signs.show(true);
}

bool MapWinChanges::tick(const Frame& f, const std::function<Env()>& env) {
    if (!f.view || !f.scene || !f.dat) return false;
    if (on_) {
        if (!read_) read_choices(env());
        if (!work_ && choice_ >= 0) start(f, env());
        if (work_ && !result_) {
            const std::scoped_lock lock(work_->lock);
            if (work_->result) {
                result_ = work_->result;
                note_ = result_->error;
                told_ = false;
                stamp_ = next_stamp();
            }
        }
    }
    if (told_ && (!on_ || f.scale == scale_)) return false;
    paint(f);
    return true;
}

// ------------------------------------------------------------- the window --

MapWinChanges::Env map_changes_env() {
    if (!castlemist::db::is_open() || !castlemist::db::usable_for_archive()) return {};
    const std::u8string at = std::filesystem::path(castlemist::db::path()).u8string();
    return {std::string(at.begin(), at.end()), castlemist::db::status().revision};
}

namespace {
std::optional<MapChangesStart> g_start;
}

void start_map_changes(MapChangesStart start) { g_start = std::move(start); }

std::unique_ptr<MapWinChanges> take_map_changes(uint32_t file, std::string& dat_path, std::optional<MftData>& old_entry) {
    auto out = std::make_unique<MapWinChanges>(file);
    const std::optional<MapChangesStart> s = std::exchange(g_start, std::nullopt);
    if (!s || s->file != file) return out;
    if (s->before_shown) {
        if (!s->before.dat_path.empty()) dat_path = s->before.dat_path;
        old_entry = s->old_entry;
        out->set_before_shown(true);
    }
    if (s->before.any()) out->pick(s->before);
    return out;
}

} // namespace castlemist::ui
