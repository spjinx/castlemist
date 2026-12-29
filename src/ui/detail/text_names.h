/// @file
/// @brief What a file is called when several game objects use it: the web API's names, then
///        the game's own text (castlemist/format/content_text_names.h). And whose it is:
///        "Dueling [Mesmer], icon" (castlemist/format/content_professions.h).

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_text_names.h"
#include "content_links.h"

namespace castlemist::ui {

struct NameChoice {
    std::string name;       ///< "" when no user has one
    castlemist::cmap::ContentRef of{0, 0};  ///< the object the name is of
    size_t others = 0;      ///< the other users that can have a name
    std::vector<castlemist::cmap::ContentRef> unknown;  ///< to ask the API for: at most 8
};

/// The name of a file from its @p users (cmap::users_of order). An object the web API
/// names comes first. Then the game's text: of an object the API was not asked about,
/// or never knows; then of one the API does not list (players never see it).
/// @p api: as NameLookup, asked only for types with a cmap::content_kind().
NameChoice choose_name(const std::vector<castlemist::cmap::ContentRef>& users, const NameLookup& api,
                       const castlemist::cmap::ContentTextNames& text);

/// How many more things use a file that shows the first of its @p minor names: of @p users
/// (cmap::users_of; those that share an id count once there), or of the objects behind the
/// names, whichever says more.
size_t minor_others(size_t users, std::span<const castlemist::cmap::ContentTextNames::FileName> minor);

/// What follows an object's name: " [Mesmer]", " [Mesmer, Thief]"; "" for none, for more
/// than three, and for a name that says it already ("Mesmer Training"). A specialization's
/// picture @p file_id adds what it is: " [Mesmer], background".
std::string profession_suffix(const castlemist::cmap::ContentProfessions& professions, const castlemist::cmap::ContentRef& of,
                              const std::string& name, uint32_t file_id);

/// The pictures of the professions themselves: {file id, "Mesmer"} from the web API's
/// /v2/professions?ids=all. The game file does not say whose they are. Empty for an answer
/// that is not one.
std::vector<std::pair<uint32_t, std::string>> profession_pictures(const std::string& json);

/// A search with a profession in it: "mesmer", "dueling [mesmer]".
struct ProfessionQuery {
    uint16_t mask = 0;  ///< the professions named; 0: none is
    std::wstring rest;  ///< the other words, as name_query_key() gives them
};
ProfessionQuery profession_query(const std::wstring& key);

} // namespace castlemist::ui
