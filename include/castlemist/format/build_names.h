/// @file
/// @brief The names and pictures of what a build is made of (build_book.h), in words of the user's own files.
/// @ingroup format
#pragma once

#include "castlemist/format/build_book.h"
#include "castlemist/format/content_text_names.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace castlemist::build {

struct Named {
    std::string name;         ///< "Skill 5491" when the files do not say
    std::string about;        ///< of a specialization or pet
    uint32_t icon = 0;        ///< a picture file; 0: none
    bool text_locked = false; ///< its description is there but cannot be read
};
struct Names {
    std::unordered_map<uint32_t, Named> skills, traits, specs, pets;   ///< by id
    static const Named& of(const std::unordered_map<uint32_t, Named>& all, uint32_t id);
};
/// Reads the names of all the book has. A few thousand texts: on a worker.
Names read_names(const Book& book, cmap::GameTexts& texts);

/// The picture files of a profession, by a build's number.
struct ProfessionPictures {
    uint32_t small = 0, large = 0;
};
ProfessionPictures profession_pictures(uint8_t profession);

/// What the web API says about skills or traits, by id: read_web_texts() of its answer to
/// /v2/skills?ids=... or /v2/traits?ids=...
std::unordered_map<uint32_t, std::string> read_web_texts(const std::string& json);

} // namespace castlemist::build
