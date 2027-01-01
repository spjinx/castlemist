#ifndef CASTLEMIST_CHARACTER_GUILD_EMBLEM_H
#define CASTLEMIST_CHARACTER_GUILD_EMBLEM_H

// Which skins show a guild's emblem, and the emblem in the web API's answer for a guild. Only its
// numbers are read: the guild's name is in the same answer and is left there.

#include <cstdint>
#include <optional>
#include <string_view>

#include "castlemist/character/manifest.h"

namespace castlemist::character {

/// The skin's model has a place for a guild's emblem (docs/research/gw2-guild-emblems.md, "Where it goes").
bool takes_guild_emblem(uint32_t skin_id);
/// A piece of @p m has a skin that does.
bool shows_guild_emblem(const CharacterManifest& m);

/// @p id is made as a guild's id is: it may go into an address.
bool is_guild_id(std::string_view id);
/// /v2/guild/<id>: the guild's emblem; none when it has not made one or the answer does not read.
std::optional<GuildEmblem> emblem_from_guild(std::string_view json);

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_GUILD_EMBLEM_H
