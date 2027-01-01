/// @file
/// @brief What a chat link holds, in words, line by line -- and one line changed: how a link is
///        put together by hand.
/// @ingroup format
///
/// link_parts() gives a line for each thing in the link, with the object it names, so a window
/// can add its picture. change_part() takes one such line and what the user typed for it (a name,
/// a number or another link) and gives the new link. Both ask a LinkWords for names: the program,
/// its command line and the tests each bring their own.
#pragma once

#include "castlemist/format/chat_link.h"
#include "castlemist/format/chat_link_facts.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::chat {

struct LinkWords {
    /// The name of an object, "" while none is known. Of a pet too (kPetType), and of a map.
    std::function<std::string(uint32_t type, uint32_t id)> name;
    /// A stored text by its number, "" while it is not known or locked.
    std::function<std::string(uint32_t text)> text;
    const LinkFacts* facts = nullptr;   ///< null: palette numbers stay numbers
    /// Every object of a type with its name; only change_part() and change_dyes() ask, to find one by name.
    std::function<std::vector<std::pair<uint32_t, std::string>>(uint32_t type)> all;
};

struct LinkPart {
    static constexpr uint32_t kNoType = 0xffffffff;
    std::string label;            ///< "Helm", "Utility 1", "Top trait"
    std::string value;            ///< its name, else what it is with its number ("Skin 1234"); "None" for an empty place
    uint32_t type = kNoType;      ///< the object's content type and id, for its picture
    uint32_t id = 0;
    bool empty = false;
    bool hidden = false;          ///< a template says not to show it
    uint8_t depth = 0;            ///< 1: belongs to the line before it
    int change = -1;              ///< what change_part() takes; -1: it stays as it is
    bool has_dyes = false;
    std::array<uint16_t, 4> dyes{};               ///< LookLink::kNoDye: none
    std::array<std::string, 4> dye_names{};
};

/// "Ranger build", "10 gold 2 silver", "Zojja's Claymore"; never empty for a link that reads.
std::string link_title(const Decoded& link, const LinkWords& words);
std::vector<LinkPart> link_parts(const Decoded& link, const LinkWords& words);
/// What the user should know before using it, a plain sentence each.
std::vector<std::string> link_notes(const Decoded& link);

struct LinkChange {
    std::string link;    ///< "" when it did not work
    std::string wrong;   ///< why not
};
/// The link with the line LinkPart::change set to @p typed. "" or "none" empties it.
LinkChange change_part(const Decoded& link, int change, const std::string& typed, const LinkWords& words);
/// What to type for it: "Skill name, ID or link".
std::string change_hint(const Decoded& link, int change);
/// The dyes of a template's line: names or numbers with commas between them, "" for none.
LinkChange change_dyes(const Decoded& link, int change, const std::string& typed, const LinkWords& words);
/// Shows a template's line, or hides it.
LinkChange change_shown(const Decoded& link, int change, bool shown);

/// The kinds of link to start by hand, each with one to start from. The items and all that has
/// a list start from their list.
struct LinkStart {
    const char* name;      ///< "Coins"
    std::string link;
};
const std::vector<LinkStart>& link_starts();

/// "12g 50s 3c", "12 gold", "125003"; false when it is no amount.
bool read_coins(const std::string& typed, uint32_t& copper);

/// The whole link as lines of text, for the command line and the decoder.
std::string link_report(const Decoded& link, const LinkWords& words);

} // namespace castlemist::chat
