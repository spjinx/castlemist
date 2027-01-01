/// @file
/// @brief What World > Find a prop asks of the app, and the model viewer's list of maps
///        (castlemist/ui/shell_prop_finder.h).

#include "castlemist/ui/shell_prop_finder.h"

#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_similar.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/world_scene.h"

#include "detail/app_state.h"
#include "detail/content_links.h"
#include "detail/map_window_loader.h"
#include "detail/what_uses.h"

#include <mutex>
#include <stdexcept>
#include <thread>

namespace castlemist::ui::shell {
namespace {

std::string path_of_archive() { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); }

std::vector<uint32_t> ids_of(uint32_t base) { return g_app && g_app->dat_loaded ? get_by_file_id(g_app->data_gw2, base) : std::vector<uint32_t>(); }

/// The names of the game and the guessed ones, and the makers' own: most props have only that.
Sliced search_props(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses) {
    co_await search_names(text, names, guesses);
    if (!g_app || !g_app->dat_loaded) co_return;
    const ui::NameKey match(name_query_key(utf8_to_wide(text)));
    for (const auto& [base, path] : g_app->index_asset_paths)
        if (match(wide_to_utf8(path))) names.push_back(base);
}

/// "only at Halloween" for each prop that is not on the map on a normal day.
world::PropStateWords state_words() {
    return [](Gw2Dat& dat, const world::WorldScene& scene) {
        std::vector<std::string> out(scene.props.size());
        const auto table = world::read_map_states(dat, 4);
        if (!table) return out;
        const world::MapChoices choices = world::map_choices(scene, table);
        const world::MapShown normal = world::show_normal_day(scene, choices);
        for (const world::MapChoice& row : choices.rows)
            for (const uint32_t tag : row.tags)
                for (const uint32_t p : choices.tags[tag].props)
                    if (p < out.size() && out[p].empty() && !normal.shows(p))
                        out[p] = row.kind == world::MapChoice::Kind::Festival ? "only at " + row.name : "not on a normal day (" + row.name + ")";
        return out;
    };
}

} // namespace

PropFinderTool::Host PropFinderTool::app_host() {
    Host h;
    h.dat_path = path_of_archive;
    h.archive = [] { return archive_generation(); };
    h.index = [] { return readable_index(); };
    h.placed = [] { return db::placed_models(); };
    h.maps_of = [](uint32_t base) { return db::maps_placing(base, SIZE_MAX); };
    h.places = [words = state_words()](Gw2Dat* dat, uint32_t map, const std::vector<uint32_t>& files, const std::atomic<bool>* stop) {
        if (!dat) throw std::runtime_error("Gw2.dat could not be opened.");
        const auto tpl = tpl::get_or_auto_load();
        if (!tpl) throw std::runtime_error("the struct template (gw2_packfile.json) is missing.");
        return world::read_prop_places(*dat, *tpl, map, files, words, stop);
    };
    h.file_ids = ids_of;
    h.base_of_file = [](uint32_t file) { return base_of_file_id(file); };
    h.is_model = [](uint32_t base) { return base_exists(base) && db::lookup(base).container == "MODL"; };
    h.name = [](uint32_t base, bool fetch) {
        RowName n = row_name(base, fetch);
        if (n.guess && n.text.starts_with("prop in ")) n.text.clear(), n.guess = false;   // the line below it says that better
        return n;
    };
    h.search = search_props;
    h.names_epoch = [] { return shell::names_epoch(); };
    h.map_names = []() -> const format::MapNames& { return shell::map_names(); };
    h.map_names_serial = [] { return shell::map_names_serial(); };
    h.want_map_names = [] { shell::want_map_names(); };
    h.uses = [](uint32_t base, bool& waiting) { return model_uses(base, waiting); };
    h.pictures = [](int size) { return similar_pictures(size); };
    h.fly = [](uint32_t map_file, const world::PropPlace& p) {
        // Most maps have two file ids: one that is open under the other stays open.
        const uint32_t open = map_file_id();
        if (open && base_of_file_id(open) == base_of_file_id(map_file)) map_file = open;
        map_open_at_prop(map_file, p.file_id, p.prop, p.pos.data());
    };
    h.open_map = [] { return map_file_id(); };
    h.open = [](uint32_t base) {
        if (base_exists(base)) open_entry(base - 1);
    };
    return h;
}

std::vector<std::string> model_uses(uint32_t base, bool& waiting, size_t most) {
    std::vector<std::string> lines = what_uses(ids_of(base), waiting);
    if (lines.size() > most) {
        const size_t more = lines.size() - most;
        lines.resize(most);
        lines.push_back("and " + format_count(more) + " more");
    }
    return lines;
}

struct ModelMapsSearch::State {
    std::mutex m;
    uint32_t wanted = 0;
    uint64_t asked = 0;      ///< counts ask(); an answer to an older one is dropped
    bool running = false, stop = false;
    std::optional<ModelMaps> done;
};

ModelMapsSearch::~ModelMapsSearch() {
    if (!s_) return;
    const std::lock_guard<std::mutex> lock(s_->m);
    s_->stop = true;
}

void ModelMapsSearch::ask(uint32_t base) {
    if (!s_) s_ = std::make_shared<State>();
    const std::lock_guard<std::mutex> lock(s_->m);
    s_->wanted = base;
    s_->done.reset();
    ++s_->asked;
    if (s_->running || !base) return;
    s_->running = true;
    std::thread([s = s_] {
        MapWinLiveThread live;   // the application's shutdown waits for it
        std::unique_lock<std::mutex> lock(s->m);
        while (!s->stop && s->wanted) {
            ModelMaps f;
            f.base = std::exchange(s->wanted, 0);
            const uint64_t asked = s->asked;
            lock.unlock();
            try {
                if (!db::usable_for_archive()) f.state = ModelMaps::State::NoIndex;
                else if (!db::status().clue_tables) f.state = ModelMaps::State::OldIndex;
                else f.maps = db::maps_placing(f.base, SIZE_MAX);
            } catch (...) {
                f.state = ModelMaps::State::NoIndex;
            }
            lock.lock();
            if (asked == s->asked) s->done = std::move(f);
        }
        s->running = false;
    }).detach();
}

std::optional<ModelMaps> ModelMapsSearch::take() {
    if (!s_) return std::nullopt;
    const std::lock_guard<std::mutex> lock(s_->m);
    return std::exchange(s_->done, std::nullopt);
}

} // namespace castlemist::ui::shell
