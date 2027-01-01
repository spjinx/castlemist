/// @file
/// @brief Opens a thing of the game in the window that shows it: a favorite, or what a chat link names.
#pragma once

#include "castlemist/ui/shell_favorites.h"

#include <cstdint>
#include <string>

namespace castlemist::shell {

class App;

/// @p base: of a file, its entry now. False: it did not open; @p why says it when there is more to say.
/// The window may still read its list: it picks the thing as soon as it is there.
bool open_thing(App& app, const castlemist::ui::shell::FavoriteThing& thing, uint32_t base, std::string& why);

/// A chat link in All chat links, with everything that is in it.
void open_chat_link(const std::string& link);

} // namespace castlemist::shell
