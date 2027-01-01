/// @file
/// @brief Reads the game's texts by number for a chat link, and tries the keys a pasted link carries.
/// @ingroup format
///
/// Many of the game's texts are locked, each with a key of its own. A link that the game makes
/// for such an item, or for such a line, has the key inside. When a user pastes one, read_texts()
/// may open that link's own texts with it, for as long as the program runs. Only that: the key
/// goes nowhere else, and no answer has it.
#pragma once

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_text_names.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::chat {

struct TextAsk {
    uint32_t text = 0;   ///< its number
    uint64_t key = 0;    ///< the key that came with it; 0: none
};
struct TextAnswer {
    enum class State : uint8_t { Missing, Blank, Locked, Open };   ///< Blank: the game has the text, with nothing in it
    uint32_t text = 0;
    State state = State::Missing;
    bool by_link = false;     ///< it was locked, and the link's key opened it
    bool bad_key = false;     ///< it has a key that does not open it
    std::string words;        ///< as stored (clean_text_name and plain_text tidy it); "" unless Open
};
/// In the order asked. Any thread. A file that cannot be read leaves its texts Missing.
std::vector<TextAnswer> read_texts(const cmap::TextSource& source, const std::vector<TextAsk>& asks);

/// The texts of an item link's keys. @p text_of tells the number of an item's text, 0 when the
/// item has none: then the link leaves the key out, and the next key stands in its place.
struct ItemKey {
    ItemText what = ItemText::Name;
    TextAsk ask;
};
std::vector<ItemKey> item_keys(const Decoded& link, const std::function<uint32_t(ItemText)>& text_of);

/// What became of a key, a plain sentence: "The link opened the item's name: Lost Sword."
std::string key_words(ItemText what, const TextAnswer& answer);

/// A stored text as people read it: without colours and marks, a line break where the game has one.
std::string plain_text(const std::string& stored);

} // namespace castlemist::chat
