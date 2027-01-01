/// @file
/// @brief Opens a thing of the game in the window that shows it (open_thing.h).

#include "open_thing.h"

#include "shell_app.h"
#include "tool_windows.h"

#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_achievements.h"
#include "castlemist/ui/shell_books.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_collectibles.h"
#include "castlemist/ui/shell_emotes.h"
#include "castlemist/ui/shell_gem_store.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_music.h"
#include "castlemist/ui/shell_recipes.h"
#include "castlemist/ui/shell_skills.h"
#include "castlemist/ui/shell_spoken.h"
#include "castlemist/ui/shell_stories.h"
#include "castlemist/ui/shell_talks.h"
#include "castlemist/ui/shell_transformations.h"

namespace castlemist::shell {
namespace {

template <class Tool>
bool show_in(void (*open)(), Tool* (*tool)(), const cm::FavoriteThing& t) {
    open();
    Tool* const there = tool();
    if (there) there->show_favorite(t.kind, t.id);
    return there != nullptr;
}

} // namespace

bool open_thing(App& app, const cm::FavoriteThing& t, uint32_t base, std::string& why) {
    using Home = cm::FavoriteHome;
    switch (cm::favorite_home(t.kind)) {
    case Home::Files:
        if (!base) return false;
        app.open_base(base);
        return true;
    case Home::Collectibles: {
        const auto kind = cm::collectible_of_favorite(t.kind);
        open_collectibles_window();
        if (!kind || !collectible_tool()) return false;
        collectible_tool()->show(*kind, static_cast<uint32_t>(t.id));
        return true;
    }
    case Home::GemStore: return show_in(open_gem_store_window, gem_store_tool, t);
    case Home::ArmorSets: return open_armor_window(app.top), armor_show_favorite(t.kind, t.id), true;
    case Home::Npcs: return open_npc_window(app.top), npc_show_favorite(t.kind, t.id), true;
    case Home::Achievements: return show_in(open_achievements_window, achievement_tool, t);
    case Home::Books: return show_in(open_books_window, book_tool, t);
    case Home::Dialogs: return show_in(open_talks_window, talk_tool, t);
    case Home::Recipes: return show_in(open_recipes_window, recipe_tool, t);
    case Home::Stories: return show_in(open_stories_window, story_tool, t);
    case Home::Transformations: return show_in(open_transformations_window, transformation_tool, t);
    case Home::SkillPreview: return show_in(open_skill_preview_window, skill_preview_tool, t);
    case Home::ChatLinks: return show_in(open_chat_links_window, chat_links_tool, t);
    case Home::Music: return show_in(open_music_window, music_tool, t);
    case Home::SpokenLines: return show_in(open_spoken_window, spoken_tool, t);
    case Home::Mounts:
        open_mounts_window();
        if (mount_tool()) mount_tool()->show(t.kind, cm::favorite_number(t.id));
        return mount_tool() != nullptr;
    case Home::Emotes: return show_in(open_emotes_window, emote_tool, t);
    case Home::Nowhere: break;
    }
    why = "This Castlemist cannot open a \"" + cm::favorite_kind_word(t.kind) + "\".";
    return false;
}

void open_chat_link(const std::string& link) {
    open_chat_links_window();
    if (!chat_links_tool()) return;
    chat_links_search_box(link);
    chat_links_tool()->search(link);
}

} // namespace castlemist::shell
