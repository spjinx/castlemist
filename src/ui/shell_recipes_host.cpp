/// @file
/// @brief The game's public list of recipes, for the marks in Tools > Recipes.

#include "detail/app_state.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/http.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/shell_collectibles.h"
#include "castlemist/ui/shell_recipes.h"

namespace castlemist::ui::shell {

/// A day-old copy beside the program, else asked for: one request, with nothing of the user.
std::vector<uint32_t> RecipeTool::app_public_recipes(std::string& why) {
    namespace fs = std::filesystem;
    const fs::path file = fs::path(cmap_cache_path()).replace_filename(L"public_recipes.json");
    std::vector<uint32_t> old;
    if (std::ifstream in(file, std::ios::binary); in)
        if (auto ids = read_id_list(std::string(std::istreambuf_iterator<char>(in), {}))) old = std::move(*ids);
    std::error_code failed;
    const auto age = fs::file_time_type::clock::now() - fs::last_write_time(file, failed);
    if (!failed && !old.empty() && age < std::chrono::hours(24)) return old;

    character::WinHttpClient http(character::HttpRules{.total_ms = 30000, .max_body = size_t{4} << 20, .anonymous = true});
    character::Gw2Api api(http, "");
    try {
        const std::string text = api.raw("/v2/recipes");
        if (auto ids = read_id_list(text); ids && !ids->empty()) {
            std::string error;
            castlemist::core::write_atomic(file, text, error);   // unsaved, it is asked for again next time
            return *ids;
        }
        why = "The game's web API gave no list.";
    } catch (const std::exception& e) {
        why = e.what();
    }
    return old;   // an older list is better than none
}

} // namespace castlemist::ui::shell
