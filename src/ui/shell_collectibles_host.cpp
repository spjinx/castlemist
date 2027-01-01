/// @file
/// @brief What Tools > Collectibles asks of the app (CollectibleTool::Host).

#include "detail/app_state.h"
#include "detail/collectible_model.h"
#include "detail/entry_picture.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/http.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_names.h"

namespace castlemist::ui::shell {
namespace {

using Tool = CollectibleTool;
constexpr int64_t kListsGood = 24 * 3600;   // seconds: asked for again after a day

int64_t now_seconds() { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

/// The web API's lists: a day-old copy beside the program, else asked for. Only the lists'
/// addresses go out, with nothing of the user.
Tool::Lists public_lists_of_the_game() {
    const std::filesystem::path file = std::filesystem::path(cmap_cache_path()).replace_filename(L"public_lists.json");
    std::optional<PublicLists> old;
    if (std::ifstream in(file, std::ios::binary); in) old = read_public_lists(std::string(std::istreambuf_iterator<char>(in), {}));
    const int64_t now = now_seconds();
    if (old && old->time <= now && now - old->time < kListsGood) return {std::make_shared<PublicLists>(std::move(*old)), {}};

    character::WinHttpClient http(character::HttpRules{.total_ms = 30000, .max_body = size_t{4} << 20, .anonymous = true});
    character::Gw2Api api(http, "");
    PublicLists fresh;
    fresh.time = now;
    std::string why;
    try {
        for (size_t k = 0; k < collect::kKinds; ++k) {
            for (const char* name : collect::public_lists(static_cast<collect::Kind>(k))) {
                const auto ids = read_id_list(api.raw("/v2/" + std::string(name)));
                if (!ids) throw std::runtime_error("The game's web API gave no list.");
                fresh.ids[k].insert(fresh.ids[k].end(), ids->begin(), ids->end());
            }
            std::ranges::sort(fresh.ids[k]);
        }
        std::string error;
        castlemist::core::write_atomic(file, write_public_lists(fresh), error);   // unsaved, it is asked for again next time
        return {std::make_shared<PublicLists>(std::move(fresh)), {}};
    } catch (const std::exception& e) {
        why = e.what();
    }
    if (old) return {std::make_shared<PublicLists>(std::move(*old)), "no newer one could be read"};
    return {nullptr, "The game's public list could not be read. " + why};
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
    h.picture = [](Gw2Dat* dat, uint32_t file, int side) { return dat ? draw_file_icon(*dat, file, side) : Picture{}; };
    h.drawn = [](Gw2Dat* dat, const Ask& ask, int side) {
        const auto head = ask.what.kind == collect::Kind::Mini ? ripper::ListHead::All : ripper::ListHead::None;
        return dat && ask.file ? draw_file_picture(*dat, ask.file, true, side, head).picture : Picture{};
    };
    h.model = [models = std::make_shared<CollectibleModels>()](Gw2Dat* dat, const Ask& ask) {
        if (!dat) return Answer{nullptr, "The archive could not be opened."};
        return models->load(*dat, ask);
    };
    h.text = [](Gw2Dat* dat, uint32_t text) {
        return dat ? cmap::GameTexts(cmap::text_source_of(*dat)).read(text).text : std::string();
    };
    h.public_lists = public_lists_of_the_game;
    h.hold_map = [] {
        acquire_content_map_reader();
        return std::shared_ptr<void>(nullptr, [](void*) { release_content_map_reader(); });
    };
    h.open_file = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    h.open_made = [](std::shared_ptr<ModelPreview> model, const std::string& title, const std::string& note) {
        show_made_model(std::move(model), title, note);
    };
    return h;
}

} // namespace castlemist::ui::shell
