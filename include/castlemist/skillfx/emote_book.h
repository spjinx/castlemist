#pragma once
/// @file
/// @brief Every emote and every finisher of the game: the move of the body, and the effects with their time, place
///        and sound.
///
/// Read once from the content packs into a small table, as the skills are (skill_book.h). The fields:
/// docs/research/gw2-emotes-finishers.md. Headless, no window.
/// @ingroup skillfx

#include "castlemist/format/cntc_pack.h"
#include "castlemist/skillfx/skill_book.h"

#include <array>
#include <cstdint>
#include <vector>

namespace castlemist::skillfx {

inline constexpr uint32_t kEmoteType = 19, kFinisherType = 55;
/// Of EmoteEffect: the races in the order asura, charr, human, norn, sylvari; male, female.
inline constexpr uint8_t kAllRaces = 5, kBothSexes = 2;

struct EmoteEffect {
    SkillPart part;                 ///< SkillPart::last_ms: how long it is there, 0 = as long as its model
    bool held = false;              ///< it is there as long as the emote goes on
    bool fades = false;             ///< when the emote is over it fades away at once; else it plays on to its end
    std::array<float, 3> from{};    ///< of one that stays: this far from the body's own place, inches, in its own directions
    uint8_t race = kAllRaces, sex = kBothSexes;   ///< only these see it on themselves
    /// @p race and @p sex below 0: a creature, which has those that are for all.
    bool fits(int body_race, int body_sex) const {
        return (race >= kAllRaces || body_race == race) && (sex >= kBothSexes || body_sex == sex);
    }
};
struct BookEmote {
    uint32_t id = 0, flags = 0;
    uint32_t pack = 0, offset = 0;      ///< its content object
    uint32_t folder = 0;                ///< row of the root pack's namespaces
    uint32_t text = 0, text_to = 0;     ///< "… waves.", "… waves at …."; numbers of game texts, 0 = none
    uint32_t unlock_text = 0;           ///< "/drink: Unlocked in ..."
    uint64_t clip = 0;                  ///< token64 of the body's clip
    std::vector<EmoteEffect> effects;
};

struct FinisherEffect {
    SkillPart part;
    uint32_t begin_ms = 0;          ///< after the first one
    bool timed = false;             ///< the finisher's own list has it, and says when it starts
};
struct BookFinisher {
    uint32_t id = 0;
    uint32_t pack = 0, offset = 0;
    uint32_t skill = 0;                     ///< the skill that does it
    uint64_t doer_clip = 0;                 ///< what the one who finishes does with their body
    std::vector<SkillPart> on_doer;         ///< what shows on that one
    std::vector<FinisherEffect> effects;    ///< on the one who lies there, by begin_ms
};

/// A creature's body, to look for the clips it has.
struct BookBody {
    uint32_t creature = 0, model = 0;
    uint32_t sounds = 0;                    ///< its sound script, 0 = none
};

struct EmoteBook {
    std::vector<BookEmote> emotes;          ///< by id
    std::vector<BookFinisher> finishers;    ///< by id
    std::vector<BookBody> bodies;           ///< by creature
    const BookEmote* emote(uint32_t id) const;
    const BookFinisher* finisher(uint32_t id) const;
};

EmoteBook read_emote_book(const cntc::PackSet& packs);

}  // namespace castlemist::skillfx
