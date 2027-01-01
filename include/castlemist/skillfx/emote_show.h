#pragma once
/// @file
/// @brief An emote or a finisher on real seconds, as a show the 3D stage of the Skill preview plays
///        (SkillShow): the parts of the body's clip one after the other, and every effect with its time.
///
/// An emote whose clip has a middle part goes on with it until somebody stops it; then its end part
/// plays. How long a player keeps it up is theirs, so the show has as many rounds as asked for.
/// A finisher needs somebody who lies on the ground: that one dies as the finisher starts. When the game
/// lets the body die is the server's to say, so the moment is ours. Pure.
/// @ingroup skillfx

#include "castlemist/skillfx/emote_book.h"
#include "castlemist/skillfx/skill_timeline.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::skillfx {

/// What to play, and on whom.
struct ActOrder {
    bool finisher = false;
    BookEmote emote;                ///< when it is no finisher
    BookFinisher how;               ///< when it is one
    int race = -1, sex = -1;        ///< of the body, as EmoteEffect; -1 = a creature
    bool goes_round = false;        ///< the game's table of emotes gives its whole clip as one that goes round
    int rounds = kRounds;           ///< of the part that goes round
    static constexpr int kRounds = 40;
};

/// A clip the body has for it, in the order they play.
struct ActClip {
    enum Kind : uint8_t { Start, Round, End, Whole, Lies, Dies };
    Kind kind = Whole;
    uint64_t name = 0;              ///< token64, with the part's number in the top four bits
    double seconds = 0;
};
const char* act_clip_word(ActClip::Kind kind);   ///< "Start", "Goes round"
/// The kind of a clip by the part number in its name.
ActClip::Kind act_clip_kind(uint64_t name);

/// A clip of an effect's model as it plays: its sound script has sounds for its moments.
struct EffectClip {
    double at = 0;                  ///< seconds of the show
    uint64_t name = 0;              ///< token64
    double seconds = 0;             ///< of the clip, how much of it plays
    double speed = 1;
    uint32_t script = 0;            ///< file id of the sound script
};

struct ActShow {
    SkillShow show;
    std::vector<ActClip> clips;
    std::vector<EffectClip> effect_clips;   ///< of the effects with a sound script
    bool loops = false;
    double round_begin = 0, round = 0;   ///< seconds: the first round starts, one round lasts
    int rounds = 0;
    double body_ends = 0;                ///< the last clip of the body is over
    /// The round that goes on at @p seconds (from 0); -1 before the first and after the last.
    int round_at(double seconds) const;
    /// The bar shows one round for all of them: from a second of the show to a second of the bar, and back.
    double bar_total() const;
    double to_bar(double seconds) const;
    double from_bar(double seconds) const;
};

/// How long the body lies there before the finisher starts. Ours: the game waits for the player.
inline constexpr double kLiesBefore = 1.0;

/// @p clips what the body has for it, with their seconds; none: the body stands still and only the effects show.
/// @p options: length, loops and after of the effects' models.
ActShow act_show(const ActOrder& order, std::vector<ActClip> clips, const TimelineOptions& options);

/// The effects @p emote shows on this body.
std::vector<EmoteEffect> effects_for(const BookEmote& emote, int race, int sex);

/// "Agrees" of "… agrees."; "" for a text that is only a placeholder.
std::string emote_text_words(const std::string& text);
/// "/drink" of "/drink: Unlocked in ..."; "" when the text starts with no command.
std::string emote_command(const std::string& unlock_text);
/// "Hitdown" of "ughhitdown04": the clip's name without the letters for the weapon and the kind of move.
std::string emote_clip_words(const std::string& clip_name);

}  // namespace castlemist::skillfx
