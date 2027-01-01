/// @file
/// @brief The Map window's prop list (castlemist/ui/shell_map_props.h): the tree, the
///        order of placements, the pictures, and what it asks of the open window.

#include "castlemist/ui/shell_map_props.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_lod_view.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/world/prop_swaps.h"
#include "castlemist/world/world_scene.h"

#include "detail/app_state.h"
#include "detail/map_window.h"
#include "detail/map_window_loader.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <map>
#include <mutex>
#include <thread>

namespace castlemist::ui::shell {
namespace {

constexpr size_t kNone = static_cast<size_t>(-1);

/// Lower case for A-Z only: the archive's paths are plain ASCII.
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::vector<std::string> words_of(const std::string& text) {
    std::vector<std::string> out;
    std::string w;
    for (char c : lower(text)) {
        if (c == '/') c = '\\';   // either slash finds a path
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!w.empty()) out.push_back(std::move(w));
            w.clear();
        } else {
            w += c;
        }
    }
    if (!w.empty()) out.push_back(std::move(w));
    return out;
}

/// A path's parts; empty ones ("a\\\\b", a leading slash) are dropped.
std::vector<std::string> parts_of(const std::string& path) {
    std::vector<std::string> out;
    std::string p;
    for (char c : path) {
        if (c == '\\' || c == '/') {
            if (!p.empty()) out.push_back(std::move(p));
            p.clear();
        } else {
            p += c;
        }
    }
    if (!p.empty()) out.push_back(std::move(p));
    return out;
}

} // namespace

// ------------------------------------------------------------------ tree --

std::vector<MapPropModel> map_prop_models(const castlemist::world::WorldScene& scene,
                                          const std::function<std::string(uint32_t)>& path_of) {
    std::vector<MapPropModel> all(scene.models.size());
    for (uint32_t i = 0; i < scene.props.size(); ++i)
        if (scene.props[i].model < all.size()) all[scene.props[i].model].props.push_back(i);
    std::vector<MapPropModel> out;
    for (uint32_t m = 0; m < all.size(); ++m) {
        if (all[m].props.empty() || scene.models[m].stand >= 0) continue;   // foliage only, or part of its stand
        all[m].model = m;
        all[m].file_id = scene.models[m].fileId;
        if (path_of) all[m].path = path_of(all[m].file_id);
        out.push_back(std::move(all[m]));
    }
    return out;
}

struct MapPropTree::Node {
    std::string name, key;           ///< key: the lower-case path of the folder
    size_t parent = kNone;
    std::map<std::string, size_t> kids;   ///< by lower-case name, so in order
    std::vector<int> items;
    size_t models = 0, placed = 0;   ///< those the filter lets through, at any depth
    bool no_path = false;
};

MapPropTree::MapPropTree() = default;
MapPropTree::~MapPropTree() = default;

size_t MapPropTree::child(size_t parent, const std::string& name, const std::string& key) {
    const std::string k = lower(name);
    if (const auto it = nodes_[parent].kids.find(k); it != nodes_[parent].kids.end()) return it->second;
    const size_t at = nodes_.size();
    nodes_[parent].kids.emplace(k, at);
    Node n;
    n.name = name;
    n.key = key;
    n.parent = parent;
    nodes_.push_back(std::move(n));
    return at;
}

void MapPropTree::set(std::vector<MapPropModel> models) {
    models_ = std::move(models);
    nodes_.assign(1, Node{});
    hay_.clear();
    node_of_.assign(models_.size(), 0);
    std::vector<std::string> leaf(models_.size());
    size_t no_path = kNone;
    for (size_t i = 0; i < models_.size(); ++i) {
        const MapPropModel& m = models_[i];
        std::vector<std::string> parts = parts_of(m.path);
        std::string hay;
        size_t at = 0;
        if (parts.empty()) {
            if (no_path == kNone) {
                // Beside the root's folders, not among them: it is always the last row.
                no_path = nodes_.size();
                Node n;
                n.name = kMapPropNoPath;
                n.key = "?";   // no folder has this name in the archive
                n.parent = 0;
                n.no_path = true;
                nodes_.push_back(std::move(n));
            }
            at = no_path;
        } else {
            for (size_t p = 0; p < parts.size(); ++p) hay += (p ? "\\" : "") + lower(parts[p]);
            leaf[i] = lower(parts.back());
            std::string key;
            for (size_t p = 0; p + 1 < parts.size(); ++p) {
                key += (p ? "\\" : "") + lower(parts[p]);
                at = child(at, parts[p], key);
            }
        }
        hay_.push_back(hay + "\n" + std::to_string(m.file_id));
        nodes_[at].items.push_back(static_cast<int>(i));
        node_of_[i] = at;
    }
    for (Node& n : nodes_)
        std::sort(n.items.begin(), n.items.end(), [&](int a, int b) {
            const std::string &x = leaf[static_cast<size_t>(a)], &y = leaf[static_cast<size_t>(b)];
            if (x != y) return x < y;
            return models_[static_cast<size_t>(a)].file_id < models_[static_cast<size_t>(b)].file_id;
        });
    set_filter(filter_);
}

void MapPropTree::reset() {
    open_.clear();
    shut_.clear();
    filter_.clear();
    set({});
}

void MapPropTree::set_filter(const std::string& text) {
    if (text != filter_) shut_.clear();
    filter_ = text;
    const std::vector<std::string> words = words_of(text);
    hit_.assign(models_.size(), 1);
    matches_ = 0;
    for (Node& n : nodes_) n.models = n.placed = 0;
    for (size_t i = 0; i < models_.size(); ++i) {
        for (const std::string& w : words)
            if (hay_[i].find(w) == std::string::npos) {
                hit_[i] = 0;
                break;
            }
        if (!hit_[i]) continue;
        ++matches_;
        for (size_t n = node_of_[i]; n != kNone; n = nodes_[n].parent) {
            ++nodes_[n].models;
            nodes_[n].placed += models_[i].props.size();
        }
    }
    rebuild_rows();
}

bool MapPropTree::is_open(const Node& n) const {
    if (!words_of(filter_).empty()) return shut_.count(n.key) == 0;
    if (const auto it = open_.find(n.key); it != open_.end()) return it->second;
    // At first: the top folders, and the group without names when there is nothing else.
    return n.no_path ? nodes_[0].kids.empty() : n.parent == 0;
}

void MapPropTree::walk(size_t at, int depth) {
    const Node& n = nodes_[at];
    if (n.models == 0) return;
    if (at != 0) {
        MapPropRow r;
        r.folder = true;
        r.depth = depth;
        r.name = n.name;
        r.open = is_open(n);
        r.models = n.models;
        r.placed = n.placed;
        rows_.push_back(std::move(r));
        row_node_.push_back(at);
        if (!rows_.back().open) return;
        ++depth;
    }
    for (const auto& [name, kid] : n.kids) walk(kid, depth);
    for (const int i : n.items) {
        const size_t k = static_cast<size_t>(i);
        if (!hit_[k]) continue;
        MapPropRow r;
        r.depth = depth;
        const std::vector<std::string> parts = parts_of(models_[k].path);
        r.name = parts.empty() ? "File " + std::to_string(models_[k].file_id) : parts.back();
        r.placed = models_[k].props.size();
        r.item = i;
        rows_.push_back(std::move(r));
        row_node_.push_back(kNone);
    }
}

void MapPropTree::rebuild_rows() {
    rows_.clear();
    row_node_.clear();
    if (nodes_.empty()) return;
    walk(0, 0);
    for (size_t n = 1; n < nodes_.size(); ++n)
        if (nodes_[n].no_path) walk(n, 0);
}

bool MapPropTree::toggle(size_t row) {
    if (row >= rows_.size() || row_node_[row] == kNone) return false;
    const Node& n = nodes_[row_node_[row]];
    if (!words_of(filter_).empty()) {
        if (!shut_.erase(n.key)) shut_.insert(n.key);
    } else {
        open_[n.key] = !is_open(n);
    }
    rebuild_rows();
    return true;
}

int MapPropTree::reveal(int item) {
    if (item < 0 || static_cast<size_t>(item) >= models_.size() || !hit_[static_cast<size_t>(item)]) return -1;
    const bool filtered = !words_of(filter_).empty();
    bool changed = false;
    for (size_t n = node_of_[static_cast<size_t>(item)]; n != kNone && n != 0; n = nodes_[n].parent) {
        if (is_open(nodes_[n])) continue;
        if (filtered) shut_.erase(nodes_[n].key);
        else open_[nodes_[n].key] = true;
        changed = true;
    }
    if (changed) rebuild_rows();
    return row_of(item);
}

int MapPropTree::row_of(int item) const {
    if (item < 0) return -1;
    for (size_t r = 0; r < rows_.size(); ++r)
        if (rows_[r].item == item) return static_cast<int>(r);
    return -1;
}

int MapPropTree::item_of_model(uint32_t model) const {
    for (size_t i = 0; i < models_.size(); ++i)
        if (models_[i].model == model) return static_cast<int>(i);
    return -1;
}

// ------------------------------------------------------------- placements --

std::vector<uint32_t> map_prop_order(const castlemist::world::WorldScene& scene, std::vector<uint32_t> placements,
                                     const float from[3]) {
    std::vector<std::pair<float, uint32_t>> v;
    v.reserve(placements.size());
    for (const uint32_t p : placements) {
        float d2 = std::numeric_limits<float>::max();
        if (p < scene.props.size()) {
            const float* w = scene.props[p].world;
            const float dx = w[12] - from[0], dy = w[13] - from[1], dz = w[14] - from[2];
            const float d = dx * dx + dy * dy + dz * dz;
            if (std::isfinite(d)) d2 = d;
        }
        v.emplace_back(d2, p);
    }
    std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < v.size(); ++i) placements[i] = v[i].second;
    return placements;
}

size_t map_prop_step(size_t at, size_t count, int by) {
    if (count == 0) return 0;
    const long long n = static_cast<long long>(count);
    long long k = (static_cast<long long>(at) + by) % n;
    if (k < 0) k += n;
    return static_cast<size_t>(k);
}

std::string map_prop_position(size_t at, size_t count) {
    return count ? std::to_string(at + 1) + " of " + std::to_string(count) : std::string();
}

// --------------------------------------------------------------- pictures --

struct MapPropPictures::State {
    Make make;
    mutable std::mutex m;
    std::condition_variable cv;
    std::vector<MapPropWant> todo;       ///< first one first
    std::optional<uint32_t> in_hand;
    std::vector<MapPropPicture> done;
    bool stop = false;
};

MapPropPictures::MapPropPictures(Make make) : s_(std::make_shared<State>()) {
    s_->make = std::move(make);
    std::thread([s = s_] {
        MapWinLiveThread live;   // the application's shutdown waits for it
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::unique_lock<std::mutex> lock(s->m);
        for (;;) {
            s->cv.wait(lock, [&] { return s->stop || !s->todo.empty(); });
            if (s->stop) return;
            const MapPropWant w = std::move(s->todo.front());
            s->todo.erase(s->todo.begin());
            s->in_hand = w.model;
            lock.unlock();
            MapPropPicture p;
            try {
                p = s->make(w);
            } catch (...) {
                p = {};   // nothing to show for it
            }
            p.model = w.model;
            lock.lock();
            s->in_hand.reset();
            if (s->stop) return;
            s->done.push_back(std::move(p));
        }
    }).detach();
}

MapPropPictures::~MapPropPictures() {
    {
        const std::lock_guard<std::mutex> lock(s_->m);
        s_->stop = true;
        s_->todo.clear();
        s_->done.clear();
    }
    s_->cv.notify_all();
}

void MapPropPictures::want(const std::vector<MapPropWant>& list) {
    {
        const std::lock_guard<std::mutex> lock(s_->m);
        s_->todo.clear();
        std::unordered_set<uint32_t> seen;
        if (s_->in_hand) seen.insert(*s_->in_hand);
        for (const MapPropPicture& p : s_->done) seen.insert(p.model);
        for (const MapPropWant& w : list)
            if (seen.insert(w.model).second) s_->todo.push_back(w);
    }
    s_->cv.notify_all();
}

std::vector<MapPropPicture> MapPropPictures::take() {
    const std::lock_guard<std::mutex> lock(s_->m);
    return std::exchange(s_->done, {});
}

size_t MapPropPictures::waiting() const {
    const std::lock_guard<std::mutex> lock(s_->m);
    return s_->todo.size() + (s_->in_hand ? 1 : 0);
}

castlemist::world::PropSwap map_prop_look(const castlemist::world::WorldScene& scene, const std::vector<uint32_t>& props) {
    std::map<castlemist::world::PropSwap, size_t> seen;
    castlemist::world::PropSwap best;
    size_t most = 0;
    for (uint32_t i : props) {
        if (i >= scene.props.size()) continue;
        const castlemist::world::PropInstance& p = scene.props[i];
        castlemist::world::PropSwap b;
        std::copy(std::begin(p.blit), std::end(p.blit), b.blit.begin());
        b.color = castlemist::world::placed_color(p.color);
        const size_t n = ++seen[b];
        if (n > most) { most = n; best = b; }
    }
    return best;
}

MapPropPicture make_map_prop_picture(Gw2Dat& dat, const MapPropWant& want, int size) {
    MapPropPicture out;
    out.model = want.model;
    try {
        std::shared_ptr<const ModelPreview> src = want.preview;
        if (!src)
        {
            MaterialBlendWords words;   // which materials take the colour
            ModelLoadOptions opts{/*wantGame=*/false, /*decodeTextures=*/false};
            opts.permutation = want.permutation;
            opts.blendWords = &words;
            opts.clothMeshes = true;
            src = load_model_by_fileid(dat, want.file_id, opts);
        }
        if (!src || size <= 0) return out;
        // Only the meshes the model view shows first (no far stand-ins over them), and
        // only the textures those use.
        ModelPreview p;
        std::vector<uint32_t> flags;
        std::vector<const ModelMeshCPU*> meshes;
        for (const ModelMeshCPU& m : src->meshes)
            if (!m.indices.empty() && !m.vertices.empty()) {
                meshes.push_back(&m);
                flags.push_back(m.meshFlags);
            }
        const std::vector<bool> shown = castlemist::extract::lod_view_default_shown(flags);
        p.materials = src->materials;
        p.textures.resize(src->textures.size());
        for (size_t i = 0; i < meshes.size(); ++i) {
            if (!shown[i]) continue;
            ModelMeshCPU m;
            m.vertices = meshes[i]->vertices;
            m.indices = meshes[i]->indices;
            m.materialIndex = meshes[i]->materialIndex;
            const int t = m.materialIndex < p.materials.size() ? p.materials[m.materialIndex].diffuseTex : -1;
            if (t >= 0 && static_cast<size_t>(t) < p.textures.size() && p.textures[static_cast<size_t>(t)].width == 0) {
                CappedTexture c;
                const ModelMaterialCPU& mat = p.materials[m.materialIndex];
                const uint32_t own = src->textures[static_cast<size_t>(t)].fileId;
                const uint32_t file = castlemist::world::swapped_texture(mat.blitSlots, own, want.look.blit);
                decode_texture_capped(dat, file, 128, c);
                if (c.mips.empty() && file != own) decode_texture_capped(dat, own, 128, c);
                if (!c.mips.empty() && c.width > 0 && c.height > 0 &&
                    c.mips[0].size() >= static_cast<size_t>(c.width) * static_cast<size_t>(c.height) * 4) {
                    ModelTextureCPU& d = p.textures[static_cast<size_t>(t)];
                    d.width = c.width;
                    d.height = c.height;
                    d.rgba = std::move(c.mips[0]);
                    // Alpha that is not a cut-out mask (gloss, mostly) must not punch holes.
                    if (!c.hasCutout)
                        for (size_t k = 3; k < d.rgba.size(); k += 4) d.rgba[k] = 255;
                    if (mat.placement_tints() && want.look.color != std::array<uint8_t, 4>{}) {
                        const std::array<float, 4> tint = castlemist::world::model_color(want.look.color);
                        for (size_t k = 0; k < d.rgba.size(); ++k)
                            if (k % 4 != 3) d.rgba[k] = static_cast<uint8_t>(std::min(255.0f, static_cast<float>(d.rgba[k]) * 2.0f * tint[k % 4]));
                    }
                }
            }
            p.meshes.push_back(std::move(m));
        }
        if (p.meshes.empty()) return out;
        castlemist::ripper::ThumbnailView view = castlemist::ripper::three_quarter_top_view();
        view.background = {0, 0, 0, 0};
        castlemist::ripper::ImageRgba img = castlemist::ripper::render_thumbnail(p, size, view);
        bool any = false;
        for (size_t k = 3; k < img.px.size() && !any; k += 4) any = img.px[k] != 0;
        if (!any) return out;
        out.size = size;
        out.rgba = std::move(img.px);
    } catch (...) {
        out.size = 0;
        out.rgba.clear();
    }
    return out;
}

std::string map_prop_textures_text(const std::vector<uint32_t>& files) {
    std::vector<uint32_t> once;
    for (uint32_t f : files)
        if (f && std::find(once.begin(), once.end(), f) == once.end()) once.push_back(f);
    if (once.empty()) return {};
    std::string s = "Textures changed: " + std::to_string(once.size()) + " (";
    for (size_t i = 0; i < once.size(); ++i) s += (i ? ", " : "") + std::to_string(once[i]);
    return s + ")";
}

// ---------------------------------------------------------- the open window --

namespace {

/// The paths fit the open map only while the archive it came from is the one open.
bool paths_fit(const MapWinPropSource& s) { return g_app && g_app->index_loaded && s.archive == archive_generation(); }

} // namespace

uint64_t map_props_window() {
    MapWinPropSource s;
    return mapwin_prop_source(s) ? s.gen : 0;
}

uint64_t map_props_stamp() {
    MapWinPropSource s;
    if (!mapwin_prop_source(s)) return 0;
    // Paths come and go with the index, all at once: their number tells which it is.
    const uint64_t paths = paths_fit(s) ? g_app->index_asset_paths.size() + 1 : 0;
    return (s.gen << 24) + paths + 1;
}

std::vector<MapPropModel> map_props_of_window() {
    MapWinPropSource s;
    if (!mapwin_prop_source(s)) return {};
    const bool fit = paths_fit(s);
    return map_prop_models(*s.scene, [&](uint32_t file_id) -> std::string {
        if (!fit) return {};
        const auto it = g_app->index_asset_paths.find(base_of_file_id(file_id));
        return it == g_app->index_asset_paths.end() ? std::string() : wide_to_utf8(it->second);
    });
}

std::unique_ptr<MapPropPictures> map_props_pictures(int size) {
    MapWinPropSource s;
    if (!mapwin_prop_source(s) || !s.dat) return nullptr;
    return std::make_unique<MapPropPictures>(
        [dat = s.dat, size](const MapPropWant& w) { return make_map_prop_picture(*dat, w, size); });
}

bool map_prop_effect_only(uint32_t model) {
    const std::shared_ptr<const ModelPreview> p = mapwin_model_preview(model);
    return p && std::none_of(p->meshes.begin(), p->meshes.end(), [](const ModelMeshCPU& m) {
        return !m.indices.empty() && !m.vertices.empty();
    });
}

bool map_prop_hidden(uint32_t model) {
    const std::shared_ptr<const ModelPreview> p = mapwin_model_preview(model);
    return p && p->placedHidden;
}

MapPropWant map_prop_want(const MapPropModel& m) {
    MapPropWant w{m.model, m.file_id, mapwin_model_preview(m.model), 0, {}};
    MapWinPropSource s;
    if (mapwin_prop_source(s)) {
        if (m.model < s.scene->models.size()) w.permutation = s.scene->models[m.model].permutation;
        w.look = map_prop_look(*s.scene, m.props);
    }
    return w;
}

std::vector<uint32_t> map_prop_placements(const MapPropModel& m, std::optional<uint32_t> from) {
    MapWinPropSource s;
    if (!mapwin_prop_source(s)) return {};
    float at[3] = {0, 0, 0};
    if (from && *from < s.scene->props.size()) {
        for (int k = 0; k < 3; ++k) at[k] = s.scene->props[*from].world[12 + k];
    } else {
        mapwin_camera_pos(at);
    }
    std::vector<uint32_t> v = map_prop_order(*s.scene, m.props, at);
    // Two placements can share one spot: the one that was clicked still comes first.
    if (from)
        if (const auto it = std::find(v.begin(), v.end(), *from); it != v.end()) std::rotate(v.begin(), it, it + 1);
    return v;
}

std::vector<uint32_t> map_prop_textures(uint32_t prop) {
    MapWinPropSource s;
    if (!mapwin_prop_source(s) || prop >= s.scene->props.size()) return {};
    const castlemist::world::PropInstance& p = s.scene->props[prop];
    castlemist::world::PropBlit blit{};
    std::copy(std::begin(p.blit), std::end(p.blit), blit.begin());
    if (const auto preview = mapwin_model_preview(p.model)) {
        castlemist::world::BlitSlots all;
        for (const ModelMaterialCPU& m : preview->materials) all.insert(all.end(), m.blitSlots.begin(), m.blitSlots.end());
        blit = castlemist::world::effective_blit(all, blit);
    }
    return {blit.begin(), blit.end()};
}

std::optional<uint32_t> map_prop_model_of(uint32_t prop) {
    MapWinPropSource s;
    if (!mapwin_prop_source(s) || prop >= s.scene->props.size()) return std::nullopt;
    return s.scene->props[prop].model;
}

bool map_prop_show(uint32_t model, uint32_t prop) { return mapwin_show_prop(model, prop); }
std::string map_prop_holds(uint32_t prop, std::shared_ptr<const castlemist::armor::StandLook>* figure) {
    return mapwin_prop_holds(prop, figure);
}
void map_prop_open_figure(uint32_t prop) {
    std::shared_ptr<const castlemist::armor::StandLook> figure;
    mapwin_prop_holds(prop, &figure);
    const ToolOpeners& o = tool_openers();
    if (!figure || !o.char_editor || !o.char_editor_build || !g_app) return;
    if (!open_character_editor(g_app->hwnd_main)) return;   // says why
    castlemist::ripper::AssemblyOptions look = figure->options;
    look.animations = false;   // the stand's pose is the stand's
    look.only_clips.clear();
    look.weapons = castlemist::ripper::WeaponPlacement::Stowed;
    o.char_editor_build(figure->manifest, look, {}, &figure->payload.look);
}
MapPropStates map_prop_states(uint32_t prop) {
    const MapWinPieceStates s = mapwin_piece_states(prop);
    if (s.labels.size() < 2) return {};
    return {s.labels, s.state, mapwin_piece_words(s)};
}
bool map_prop_switch(uint32_t prop, int state) { return mapwin_switch_piece(prop, state); }
bool map_prop_switch_next(uint32_t prop) {
    const int next = mapwin_next_state(mapwin_piece_states(prop));
    return next >= 0 && mapwin_switch_piece(prop, next);
}
void map_prop_clear() { mapwin_clear_prop(); }
void map_prop_open(uint32_t file_id) { navigate_to_file_id(file_id); }

} // namespace castlemist::ui::shell
