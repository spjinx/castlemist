/// @file
/// @brief The table of the program's windows (castlemist/ui/shell_windows.h).

#include "castlemist/ui/shell_windows.h"

#include "castlemist/ui/shell_commands.h"
#include "detail/app_state.h"

#include <algorithm>
#include <cctype>

namespace castlemist::ui::shell {
namespace {

using enum Subject;
constexpr WindowNeeds Dat = WindowNeeds::Archive;
constexpr WindowNeeds None = WindowNeeds::Nothing;

std::vector<std::string> words(std::string_view s) {
    std::vector<std::string> out(1);
    for (char ch : lower_text(std::string(s))) {
        if (ch != ' ' && ch != '\t') out.back() += ch;
        else if (!out.back().empty()) out.emplace_back();
    }
    if (out.back().empty()) out.pop_back();
    return out;
}

// The name with an '&' before its letter key: the first letter of a word if one is free,
// else any letter. @p used gets the one taken.
std::wstring with_letter_key(std::string_view name, std::string& used) {
    size_t at = std::string_view::npos;
    for (const bool starts : {true, false}) {
        for (size_t i = 0; i < name.size() && at == std::string_view::npos; ++i) {
            if (!std::isalpha(static_cast<unsigned char>(name[i])) || (starts && i > 0 && name[i - 1] != ' ')) continue;
            const char key = static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
            if (used.find(key) == std::string::npos) used += key, at = i;
        }
        if (at != std::string_view::npos) break;
    }
    std::string text(name);
    if (at != std::string_view::npos) text.insert(at, 1, '&');
    return utf8_to_wide(text);
}

} // namespace

// One row for each window, in menu order. The icons are in both Windows icon fonts.
const std::vector<WindowRow>& windows() {
    static const std::vector<WindowRow> rows = {
        {"tools.character-editor", "Character Creation", "Dress a character and pose it", "\uE771", Characters, Dat,
         ID_TOOLS_CHARACTER_EDITOR, 0, "", "Character Creation (Game 1:1)"},
        {"tools.character", "Character Ripper", "Get one of your own characters from your account", "\uE8D4", Characters, Dat,
         ID_TOOLS_CHARACTER, 0, "", "Character Ripper (GW2 API)"},
        {"tools.npc", "NPC catalogue", "Find people and creatures of the game", "\uE716", Characters, Dat,
         ID_TOOLS_NPC_CATALOGUE, 0, "", ""},
        {"tools.armor-sets", "Armor sets", "See every armor set on a body", "\uEA18", Characters, Dat,
         ID_TOOLS_ARMOR_SETS, 0, "", ""},
        {"tools.transformations", "Transformations", "What a character can turn into", "\uE8AB", Characters, Dat,
         ID_TOOLS_TRANSFORMATIONS, 0, "", "tonics, elite skills"},
        {"tools.mounts", "Mounts and more", "Mounts, gliders, jade bots and mail carriers", "\uE805", Characters, Dat,
         ID_TOOLS_MOUNTS, 0, "", "magic doors"},
        {"tools.emotes", "Emotes and finishers", "See every emote and finisher played", "\uE76E", Characters, Dat,
         ID_TOOLS_EMOTES, 0, "", "dances, moves of the body"},
        {"tools.skill-preview", "Skill preview", "See a character do a skill", "\uE945", Characters, Dat,
         ID_TOOLS_SKILL_PREVIEW, 0, "", ""},
        {"tools.builds", "Builds", "Look at a build link, or make your own build", "\uE9E9", Characters, Dat,
         ID_TOOLS_BUILDS, 0, "", "see a build link"},
        {"tools.pose", "Pose the model", "Bend the joints of the model on show", "\uE759", Characters, Dat,
         ID_TOOLS_POSE, 0, "", "Pose the model on show (bend its joints)"},
        {"tools.guild-emblem", "Guild emblem", "Make a guild emblem and save it", "\uE7C1", Characters, Dat,
         ID_TOOLS_GUILD_EMBLEM, 0, "", ""},

        {"tools.achievements", "Achievements", "All achievements, titles and masteries", "\uEB95", GameLists, Dat,
         ID_TOOLS_ACHIEVEMENTS, 0, "", "Achievements (with titles and masteries)"},
        {"tools.stories", "Stories", "The game's stories, step by step", "\uE7BC", GameLists, Dat,
         ID_TOOLS_STORIES, 0, "", "Stories (the game's quests in order)"},
        {"tools.books", "Books", "Read the game's books, letters and notes", "\uE8F1", GameLists, Dat,
         ID_TOOLS_BOOKS, 0, "", ""},
        {"tools.dialogs", "Dialogs", "What people in the game say", "\uE8F2", GameLists, Dat,
         ID_TOOLS_TALKS, 0, "", "Dialogs (what people in the game say aloud)"},
        {"tools.recipes", "Recipes", "What goes into an item, and what it is used for", "\uEC7A", GameLists, Dat,
         ID_TOOLS_RECIPES, 0, "", "Recipes (what goes into it, what it goes into)"},
        {"tools.gem-store", "Gem Store", "Outfits, skins and all the shop can sell", "\uE719", GameLists, Dat,
         ID_TOOLS_GEM_STORE, 0, "", "packages"},
        {"tools.collectibles", "Collectibles", "Mount skins, minis, novelties, gliders and outfits", "\uEB51", GameLists, Dat,
         ID_TOOLS_COLLECTIBLES, 0, "", ""},
        {"tools.chat-links", "All chat links", "Links for items, skills, skins and map points", "\uE71B", GameLists, Dat,
         ID_TOOLS_CHAT_LINKS, 0, "", ""},
        {"tools.museum", "Museum", "What the game's makers left behind", "\uE825", GameLists, Dat,
         ID_TOOLS_MUSEUM, 0, "", ""},

        {"tools.map-window", "Map Window", "Fly or walk through a map", "\uE707", World, Dat,
         ID_TOOLS_MAP_WINDOW, 0, "Ctrl+M", ""},
        {"tools.world-map", "World map", "The game's own map of the world", "\uE909", World, Dat,
         ID_TOOLS_WORLD_MAP, 0, "", ""},
        {"tools.find-prop", "Find a prop", "Every map a model stands on, and where", "\uE7B8", World, Dat,
         ID_TOOLS_FIND_PROP, 0, "", "every map it stands on"},
        {"tools.homestead", "Homestead or guild hall", "Walk through a homestead or guild hall you saved", "\uE80F", World, Dat,
         ID_TOOLS_HOMESTEAD, 0, "", "Open a homestead or guild hall layout"},

        {"view.texture-gallery", "Texture Gallery", "All pictures of the game as small images", "\uE8B9", PicturesSound, Dat,
         ID_VIEW_TEXTURE_GALLERY, 0, "", ""},
        {"view.particle-browser", "Particle Browser", "Find effects and see them move", "\uE706", PicturesSound, Dat,
         ID_VIEW_PARTICLE_BROWSER, 0, "", ""},
        {"tools.picture-search", "Search by picture", "Find a game picture that looks like yours", "\uE773", PicturesSound, Dat,
         ID_TOOLS_PICTURE_SEARCH, 0, "", ""},
        {"tools.music", "Music player", "The game's music, by map", "\uEC4F", PicturesSound, Dat,
         ID_TOOLS_MUSIC, 0, "", ""},
        {"tools.spoken-lines", "Spoken lines", "Find a voice line and play it", "\uE720", PicturesSound, Dat,
         ID_TOOLS_SPOKEN_LINES, 0, "", ""},

        {"tools.favorites", "Favorites", "What you starred, and your collections", "\uE734", Tools, None,
         ID_TOOLS_FAVORITES, 0, "", ""},
        {"tools.one-page", "All about it", "All the files say about an item, skill or creature", "\uE946", Tools, Dat,
         ID_TOOLS_ONE_PAGE, 0, "", "one page for an item, skill, creature or file"},
        {"tools.compare", "Compare two files", "Two files side by side", "\uE89A", Tools, Dat,
         ID_TOOLS_COMPARE, 0, "", "models, textures, fields or bytes"},
        {"tools.whats-new", "What's new in the update", "What the last game update changed", "\uE789", Tools, Dat,
         ID_TOOLS_WHATS_NEW, 0, "", "What's new in the last game update"},
        {"tools.manifests", "Manifests", "The lists of files the game loads", "\uE71D", Tools, Dat,
         ID_TOOLS_MANIFESTS, 0, "", "Manifests (the game's load lists)"},
        {"tools.unused-files", "Files nothing uses", "Files that no other file asks for", "\uEA99", Tools, Dat,
         ID_TOOLS_UNUSED_FILES, 0, "", ""},
        {"tools.exe-shaders", "Shaders in the program", "Shaders inside the game program", "\uE943", Tools, None,
         ID_TOOLS_EXE_SHADERS, 0, "", "Shaders in the game program"},
        {"tools.chat-link", "Decode a chat link", "Paste a link and see what it is", "\uE785", Tools, None,
         ID_TOOLS_DECODE_LINK, 0, "", "Decode Chat Link"},
        {"tools.token-decoder", "Decode a token", "Turn a token or file name into text or a number", "\uE8EF", Tools, None,
         ID_TOOLS_DECODE_TOKEN, 0, "", "Decode Token / Filename Bytes"},
        {"tools.addons", "Add-ons", "Viewers other people made", "\uEA86", Tools, None,
         ID_TOOLS_ADDONS, 0, "", ""},

        {"tools.setup", "Set up castlemist", "Choose the game folder and build the index", "\uE90F", Help, None,
         ID_TOOLS_SETUP, 0, "", "Set up castlemist (game folder, template, index)"},
        {"tools.data-status", "Data status", "See if all your data is up to date", "\uE95E", Help, None,
         ID_TOOLS_DATA_STATUS, 0, "", "Data status (is everything current?)"},
        {"tools.download-names", "Download all game names", "Get names from the official web service", "\uE896", Help, None,
         ID_TOOLS_DOWNLOAD_NAMES, 0, "", "Download all game names (GW2 API, optional)"},
        {"shell.settings", "Settings", "New versions, wiki pages and missing names", "\uE713", Help, None,
         0, kShellCommandBase + 5, "", "options preferences"},
    };
    return rows;
}

const char* subject_name(Subject s) {
    switch (s) {
    case Characters: return "Characters";
    case GameLists: return "Game lists";
    case World: return "World";
    case PicturesSound: return "Pictures and sound";
    case Tools: return "Tools";
    case Help: return "Help";
    }
    return "";
}

const std::vector<Subject>& subjects() {
    static const std::vector<Subject> all = {Characters, GameLists, World, PicturesSound, Tools, Help};
    return all;
}

const WindowRow* find_window(std::string_view id) {
    for (const WindowRow& w : windows())
        if (id == w.id) return &w;
    return nullptr;
}

std::vector<const WindowRow*> find_windows(std::string_view query) {
    const std::vector<std::string> want = words(query);
    std::vector<const WindowRow*> in_name, others;
    for (const WindowRow& w : windows()) {
        const std::string name = " " + lower_text(w.name);
        const std::string hay = name + " " + lower_text(w.line) + " " + lower_text(subject_name(w.subject)) + " " + lower_text(w.was);
        if (!std::all_of(want.begin(), want.end(), [&](const std::string& q) { return hay.find(q) != hay.npos; })) continue;
        const bool first = want.empty() || name.find(" " + want.front()) != name.npos;
        (first ? in_name : others).push_back(&w);
    }
    in_name.insert(in_name.end(), others.begin(), others.end());
    return in_name;
}

void append_windows(HMENU menu, Subject s) {
    std::string used;
    for (const WindowRow& w : windows()) {
        if (w.subject != s || !w.legacy_id) continue;
        std::wstring text = with_letter_key(w.name, used);
        if (*w.shortcut) text += L"\t" + utf8_to_wide(w.shortcut);
        AppendMenuW(menu, MF_STRING, w.legacy_id, text.c_str());
    }
}

std::string menu_place(std::string_view command_id) {
    const Command* c = find_command(command_id);
    if (!c) return {};
    std::string title = c->title;
    if (title.ends_with("...")) title.resize(title.size() - 3);
    return *c->menu ? std::string(c->menu) + " > " + title : title;
}

std::wstring menu_place_w(std::string_view command_id) { return utf8_to_wide(menu_place(command_id)); }

std::string needs_dat() { return "Open Gw2.dat first (" + menu_place("file.open") + ")."; }

std::string needs_index() {
    return "This needs the index of your game files. " + menu_place("tools.setup") + " builds it.";
}

} // namespace castlemist::ui::shell
