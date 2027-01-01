/// @file
/// @brief The command table of castlemist/core/cli_reference.h: gw2dat_cli,
///        gw2index and castlemist.exe.
///
/// Every flag here is one the program reads (tools/gw2dat_cli/main.cpp,
/// tools/gw2index/gw2index.cpp, src/ui/shell_bridge.cpp); the fallbacks are the
/// values those sources use when a flag is absent. tests/test_cli_reference.cpp
/// compares this table with the sources in both directions.

#include "cli_reference_detail.h"

namespace castlemist::cli::detail {
namespace {

using V = Value;

// The groups (cli_reference.cpp, groups()).
constexpr const char* kInspect = "Inspect";
constexpr const char* kExtract = "Extract / Export";
constexpr const char* kModels = "Models";
constexpr const char* kMaps = "Maps / World";
constexpr const char* kNpc = "NPC / Character";
constexpr const char* kText = "Text / Audio";
constexpr const char* kEffects = "Effects";
constexpr const char* kCensus = "Census / Research";
constexpr const char* kIndex = "Index";
constexpr const char* kApp = "Castlemist";

constexpr const char* kCli = "gw2dat_cli";

Flag f(const char* name, V v, const char* hint, const char* help, const char* fallback = "") {
    Flag x;
    x.name = name;
    x.value = v;
    x.hint = hint;
    x.help = help;
    x.fallback = fallback;
    return x;
}
Flag sw(const char* name, const char* help) { return f(name, V::None, "", help); }
Flag choice(const char* name, const char* choices, const char* help, const char* fallback = "") {
    Flag x = f(name, V::Choice, choices, help, fallback);
    x.choices = choices;
    return x;
}
Flag req(Flag x) {
    x.required = true;
    return x;
}
/// One of the alternatives numbered @p group.
Flag one(int group, Flag x) {
    x.one_of = group;
    return x;
}

Flag dat() { return req(f("dat", V::Dat, "<Gw2.dat>", "The archive to read.")); }
Flag keep_far_copies() {
    return sw("keep-far-copies", "Keep the far copies: the rough ones the game shows at a distance. Without this they are left out.");
}
Flag dat_opt(const char* help) { return f("dat", V::Dat, "<Gw2.dat>", help); }
Flag tpl() {
    return req(f("template", V::Template, "<gw2_packfile.json>", "The struct template the packfiles are read with."));
}
Flag tpl_opt() {
    return f("template", V::Template, "<gw2_packfile.json>", "The struct template the packfiles are read with.",
             "the usual locations (dumps/packfile/gw2_packfile.json)");
}
Flag index_db(const char* help = "The index database (gw2index builds it). It is used only when it is a complete index of --dat.") {
    return f("index", V::IndexDb, "<gw2_index.db>", help, "dumps/index/gw2_index.db under the castlemist folder");
}
Flag cmap() {
    return f("cmap", V::InFile, "<content_map.bin>",
             "The content map cache. A missing one is built from --dat and the index, and saved here.",
             "content_map.bin beside the program");
}
Flag npc_cache() {
    return f("npc-cache", V::InFile, "<npc_catalogue.json>",
             "The NPC catalogue cache. A missing one is built from --dat, the content map and the index, and saved here.",
             "npc_catalogue.json beside the program");
}
Flag file_id(const char* help = "The entry, by its game file id.") { return f("file-id", V::FileId, "N", help); }
Flag base_id(const char* help = "The entry, by its base id (1-based).") { return f("base-id", V::BaseId, "N", help); }
Flag mft_row() { return f("index", V::MftRow, "N", "The entry, by its 0-based MFT row (base id - 1)."); }

/// --index N | --base-id N | --file-id N: one entry (main.cpp, resolve_index).
void entry(std::vector<Flag>& v, bool required = true) {
    for (Flag x : {file_id(), base_id(), mft_row()}) {
        x.required = required;
        v.push_back(one(1, x));
    }
}

/// The outfit over the armor: the account does not say which one a character wears.
Flag outfit() { return f("outfit", V::Id, "ID", "Wear this outfit over the armor.", "none"); }
Flag no_outfit_helm() { return sw("no-outfit-helm", "With --outfit: leave its hat, helm or mask off."); }
Flag dress() { return f("dress", V::Text, "NAME", "Wear this look, saved for the character in the Character Ripper's Dress up page.", "none"); }
Flag dress_file() { return f("dress-file", V::InFile, "<json>", "With --dress: the file the look is in.", "the app's dress_looks.json"); }
Flag infusion() { return f("infusion", V::Id, "ID", "Show this infusion on the character, by its item id (look-options lists them). 0 takes the worn one off.", "the one in the manifest"); }
void outfit_flags(std::vector<Flag>& v) {
    v.push_back(dress());
    v.push_back(dress_file());
    v.push_back(infusion());
    v.push_back(outfit());
    v.push_back(no_outfit_helm());
}

/// The look flags look-set and character-assemble share.
void look_flags(std::vector<Flag>& v) {
    v.push_back(f("face", V::Number, "N", "Face, as look-options numbers them."));
    v.push_back(f("hair", V::Number, "N", "Hair style."));
    v.push_back(f("beard", V::Number, "N", "Beard; -1 for none."));
    v.push_back(f("ears", V::Number, "N", "Ears (the races that have them)."));
    v.push_back(f("skin-color", V::Id, "ID", "Skin colour id, from the race's skin palette."));
    v.push_back(f("hair-color", V::Id, "ID", "Hair colour id, from the race's hair palette."));
    v.push_back(f("hair-color2", V::Id, "ID", "Second hair colour id (highlights, accessories)."));
    v.push_back(f("eye-color", V::Id, "ID", "Eye colour id."));
    v.push_back(f("pattern", V::Number, "N", "Body pattern (charr fur, sylvari)."));
    v.push_back(f("pattern-color", V::Id, "ID", "Pattern colour id."));
    v.push_back(f("glow-color", V::Id, "ID", "Sylvari glow colour id."));
    v.push_back(f("glow-intensity", V::Number, "0..2", "Sylvari glow strength."));
    v.push_back(f("physique", V::Number, "N", "Body physique preset."));
    v.push_back(f("sliders", V::Text, "Name=value,...", "Face sliders by the game's names, 0 to 1 with 0.5 the middle, such as \"Iris Size=1,Jaw Width=0.86\"."));
}

Command cmd(const char* name, const char* group, const char* summary, const char* example, std::vector<Flag> flags) {
    Command c;
    c.program = kCli;
    c.name = name;
    c.group = group;
    c.summary = summary;
    c.example = example;
    c.flags = std::move(flags);
    return c;
}
Command writes(Command c) {
    c.writes = true;
    return c;
}
Command online(Command c) {
    c.online = true;
    return c;
}
Command notes(Command c, const char* text) {
    c.notes = text;
    return c;
}
Command positional(Command c, const char* text) {
    c.positional = text;
    return c;
}

std::vector<Flag> with_entry(std::vector<Flag> before, std::vector<Flag> after = {}, bool required = true) {
    entry(before, required);
    before.insert(before.end(), after.begin(), after.end());
    return before;
}

// ------------------------------------------------------------------ inspect --

void inspect(std::vector<Command>& t) {
    t.push_back(writes(cmd("problem-report", kInspect, "Save a plain text problem report on this PC. Nothing is sent.",
                           "gw2dat_cli problem-report --out report.txt",
                           {req(f("out", V::OutFile, "<report.txt>", "Write the report here.")),
                            dat_opt("Compare the data files with this game archive."), index_db(), tpl_opt(),
                            f("cmap", V::InFile, "<content_map.bin>", "Check this content map.", "beside the program")})));
    t.push_back(cmd("info", kInspect, "The archive's header: version, chunk size, MFT place and the entry, file-id and base-id counts.",
                    "gw2dat_cli info --dat Gw2.dat", {dat()}));
    t.push_back(notes(
        cmd("list", kInspect, "MFT rows as stored: offset, size, compression flag, entry flag, uncompressed size and CRC. With --filter or --sort: the files that are what you ask for.",
            "gw2dat_cli list --dat Gw2.dat --index gw2_index.db --filter \"triangles>=50000, glow=yes\" --sort triangles",
            {dat(), f("offset", V::Number, "K", "The first row to list.", "0"),
             f("limit", V::Number, "N", "How many rows to list.", "100"),
             f("filter", V::Text, "FACTS", "What the files have to be, with commas between: a fact, then >=, <= or =, then a number, yes, no or a format."),
             f("sort", V::Text, "FACT", "Sort by a fact that is a number, the highest first. Files without it are left out."),
             sw("lowest-first", "With --sort: the lowest first."), index_db()}),
        "The facts of models: triangles, vertices, size (longest side in metres), parts, materials, clips (in the file itself), bones, has-clips, effects, glow, rig, shapes."
        " Of pictures: long-side, width and height in pixels, format. Of every file: file-size in KB."
        " \"couldNotBeRead\" counts the files that may fit but could not be read; they are left out. An index from an older version has to be updated first."));
    t.push_back(notes(
        cmd("lookup", kInspect, "Maps a file id to its base id and MFT row, a base id to its file ids, or searches ids by their leading digits.",
            "gw2dat_cli lookup --dat Gw2.dat --file-id 1200313",
            {dat(), one(1, req(file_id("A file id: its base id, whether the file-id table has it, and its MFT row."))),
             one(1, req(base_id("A base id: the file ids that map to it, and its MFT row."))),
             one(1, req(f("search-file-id", V::Number, "N", "File ids that start with these digits."))),
             one(1, req(f("search-base-id", V::Number, "N", "Base ids that start with these digits.")))}),
        "\"mftIndex\" is the 0-based MFT row (base id - 1), the value --index takes elsewhere; a miss is null."));
    t.push_back(notes(
        cmd("manifests", kInspect, "The game's own load lists out of Local.dat: the groups, one group's files, or the groups that hold a file.",
            "gw2dat_cli manifests --dat Gw2.dat --group Global --limit 50",
            {f("local-dat", V::InFile, "<Local.dat>", "The game's own small archive.", "%APPDATA%\\Guild Wars 2\\Local.dat"),
             dat_opt("The archive. When given, the answer also says which files it has."),
             one(1, f("group", V::Text, "NAME", "One group's files.", "every group is listed")),
             one(1, f("file-id", V::Id, "N", "The groups that hold this file.")),
             f("offset", V::Number, "K", "With --group: the first file to list.", "0"),
             f("limit", V::Number, "N", "With --group: how many files to list.", "100"),
             sw("missing", "With --group and --dat: only the files the archive does not have.")}),
        "Only the lists are read from Local.dat, nothing about your account. Close the game if the file cannot be opened."));
    t.push_back(writes(notes(
        cmd("unused-files", kInspect, "The files that nothing Castlemist can read uses: counts by kind, and the list.",
            "gw2dat_cli unused-files --dat Gw2.dat --index gw2_index.db --cache file_links.bin --group Models",
            {dat(), index_db(), tpl_opt(),
             f("cache", V::OutFile, "<file>", "Keeps the links between the files here, and reads them from here the next time.",
               "the whole archive is read each time (1 to 5 minutes)"),
             f("exe", V::InFile, "<Gw2-64.exe>", "The game's program, for the files it asks for itself. It is read, never run.", "the one beside the archive"),
             f("local-dat", V::InFile, "<Local.dat>", "The game's load lists.", "%APPDATA%\\Guild Wars 2\\Local.dat"),
             f("group", V::Text, "NAME", "Only this kind: Models, Effects, Pictures, Sounds, Animations, Movies, Maps, Texts or Other.", "every kind"),
             f("limit", V::Number, "N", "How many files to list.", "100"),
             f("save", V::OutFile, "<list.csv>", "Write the whole list, as .csv or .txt.")}),
        "The game's server, or a part nobody can read yet, may still ask for a listed file. A file that only listed files use stands under them.")));
    t.push_back(writes(positional(notes(
        cmd("picture-search", kInspect, "Which textures of the archive look like a picture: a screenshot's part, a saved icon, or another texture.",
            "gw2dat_cli picture-search icon.png --dat Gw2.dat --index gw2_index.db --cache gw2_picture_prints.bin",
            {dat(), index_db(),
             f("image", V::InFile, "<file>", "The picture, in place of the first word."),
             file_id("A texture of the archive, in place of a picture file."), base_id("The same by its base id (1-based)."),
             f("cache", V::OutFile, "<file>", "Keeps the descriptions of all textures here (about 100 MB), and reads only new and changed files the next time.",
               "every texture is read each time (some minutes)"),
             f("crop", V::Text, "x,y,w,h", "Only this part of the picture, in its pixels.", "all of it"),
             f("limit", V::Number, "N", "How many results to list. Equal pictures in more files are one.", "20"),
             f("cmap", V::OutFile, "<file>", "The content map: adds what each result belongs to. It is built when the file is not there.")}),
        "alike is 0 to 100. same says that it is most likely the same picture. With state \"nothing\" no texture is like it. "
        "Normal maps and one-channel masks are not compared."), "<image>")));
    t.push_back(notes(
        cmd("addons", kInspect, "The add-ons (viewers other people made) in Castlemist's add-ons folder; and for those who write one: check it and try it.",
            "gw2dat_cli addons --check my-addon",
            {f("dir", V::InDir, "<folder>", "Lists the add-ons in this folder.", "the add-ons folder beside Castlemist's settings"),
             f("check", V::InDir, "<folder>", "Checks this one add-on: its addon.json and its files. Nothing is started."),
             f("run", V::InDir, "<folder>", "Runs this one add-on, switched on or not, and says what it answered."),
             f("file", V::InFile, "<file>", "With --run: the file it is given."),
             dat_opt("With --run: the archive its file comes from. Name the file by one of the next three."),
             one(1, file_id()), one(1, base_id()), one(1, mft_row())}),
        "An add-on is somebody else's program and can do on this PC what you can do: run only one you trust."));
    t.push_back(notes(
        writes(cmd("exe-shaders", kInspect, "The shaders inside the game's program file (Gw2-64.exe): what they take, a guess at their use, pictures of them, and saving them.",
            "gw2dat_cli exe-shaders --dat Gw2.dat --find water --out shaders",
            {dat_opt("The archive. The program beside it is read."),
             f("exe", V::InFile, "<Gw2-64.exe>", "The game's program, when it is somewhere else.", "the one beside --dat"),
             index_db("With --dat: also lists the shader files of the archive that have the very same code."),
             choice("kind", "vertex|pixel|compute", "Only shaders of this kind.", "every kind"),
             f("find", V::Text, "TEXT", "Only shaders with these words in their id, use, values, textures or inputs."),
             f("limit", V::Number, "N", "The most shaders listed; 0 lists all of them. Saving is not limited.", "100"),
             f("out", V::OutDir, "<dir>", "Save the shaders found here, each as .dxbc and .txt, with shaders.txt, a table of them."),
             f("pictures", V::OutDir, "<dir>", "Draw the shaders found and save a PNG of each here, with pictures.txt, a table of them."),
             f("size", V::Number, "N", "With --pictures: pixels a side, 16 to 1024.", "256"),
             sw("software", "With --pictures: draw without the graphics card."),
             tpl_opt()})),
        "The program is only read, never started or changed. A shader that is in it several times is listed once. "
        "Without --kind and --find, --out also saves the pictures inside the program. "
        "--pictures draws each shader on a stand-in shape with stand-in textures and values; the game's own look can differ."));
    t.push_back(cmd("resolve", kInspect, "Reads one number both as a base id and as a file id, and says what each entry is, to tell which kind an id is.",
                    "gw2dat_cli resolve --dat Gw2.dat --id 477426",
                    {dat(), req(f("id", V::Id, "N", "The number to read both ways.")), tpl_opt()}));
    t.push_back(notes(
        cmd("sniff", kInspect, "What one entry is, in the browser's own words: its type, category, label, file extension and size.",
            "gw2dat_cli sniff --dat Gw2.dat --base-id 477426", with_entry({dat()}, {tpl_opt()})),
        "The answer comes from the same code as the browser's tree, but from this one file alone: a model's animation, a string table's language and a font's glyph pages need the app's index (\"notChecked\" says so). The template is only read for models and manifests."));
    t.push_back(writes(notes(
        cmd("parse", kInspect, "One packfile as a tree of named fields, read with the struct template.",
            "gw2dat_cli parse --dat Gw2.dat --file-id 1200313 --template gw2_packfile.json --max-depth 4",
            with_entry({one(2, req(dat_opt("The archive to read the entry from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed packfile on disk, instead of an archive entry."))), tpl()},
                       {f("max-depth", V::Number, "D", "How deep the tree goes.", "6"),
                        f("out", V::OutFile, "<json>", "Write the tree here and print only a short report.", "the tree is printed")},
                       false)),
        "Give --data, or --dat with one of --index, --base-id and --file-id.")));
    t.push_back(notes(
        cmd("compare", kInspect, "Two files against each other, as in Tools > Compare two files: the facts, what only one has, the fields and the bytes that differ.",
            "gw2dat_cli compare --dat Gw2.dat --left 374341 --right 366931 --template gw2_packfile.json",
            {dat(), req(f("left", V::BaseId, "N", "The first file, by its base id.")), req(f("right", V::BaseId, "N", "The second one.")), tpl_opt(),
             f("max", V::Number, "N", "At most this many differences in each list.", "50")}),
        "\"words\" is the result in one line. Models are compared by meshes, clips, textures and bones, textures by their pixels. Records in a list are matched by their id or name when they have one. Without a template only bytes and textures can be compared."));
    t.push_back(positional(notes(
        cmd("similar", kInspect, "The models like one model: the same mesh with other textures, shared meshes, nearly the same shape, look-alikes and the same skeleton.",
            "gw2dat_cli similar 226317 --index gw2_index.db",
            {base_id("The model, when it is not given as the first word."),
             f("max", V::Number, "N", "At most this many models, closest first.", "50"), index_db(),
             dat_opt("The archive. When given, the index must be a complete one of it.")}),
        "Reads only the index. An index from an older version has to be updated first. \"points\" is the share of points in common (0 to 1), \"spread\" how differently the surface is spread (0 is the same). \"older\" compares file ids."),
        "<base id>"));
    t.push_back(online(notes(
        cmd("users", kInspect, "What uses a file: the content objects that list it as an asset, with chat links and the items that grant them.",
            "gw2dat_cli users --file-id 1200313 --names",
            {one(1, req(file_id("The file to look up."))),
             one(1, req(base_id("A base id: its file ids are looked up (needs --dat)."))),
             one(1, req(f("content-type", V::Id, "T", "The reverse: the files of one content object (with --content-id)."))),
             one(1, req(f("sample-type", V::Id, "T", "Research: the first few file ids used by objects of content type T."))),
             f("content-id", V::Id, "N", "The content object's id, with --content-type."),
             sw("names", "Add display names from the public GW2 API (goes online, no key)."),
             dat_opt("The archive, for --base-id and for building a missing content map."), cmap(), index_db()}),
        "Needs the content map: --cmap, or --dat with an index.")));
    t.push_back(cmd("palette", kInspect, "The colour palettes of the content map, or one palette's colours with their first material's shift.",
                    "gw2dat_cli palette --id 21",
                    {f("id", V::Id, "N", "One palette's colours.", "every palette is listed (id, base, size)"),
                     dat_opt("The archive, for building a missing content map."), cmap(), index_db()}));
    t.push_back(notes(
        cmd("content", kInspect, "The archive's content folders (namespaces) or its content objects, with their recovered names.",
            "gw2dat_cli content --dat Gw2.dat --objects --type 48 --proven",
            {dat(), sw("namespaces", "List the content folders."),
             sw("objects", "List the content objects: type, folder, name and whether the name is proven."),
             sw("fields", "What is known about the parts of the objects of one type: links, texts, times, ranges. Needs --type."),
             f("id", V::Text, "N,N", "With --fields: only the objects with these ids (their number, for a type without ids).", "every object of the type"),
             sw("verify-names", "With --namespaces: check candidate names against the folders' hashes."),
             f("type", V::Text, "N|label", "With --objects or --fields: only this content type, by number or by label (Item, Skin, Minipet...).",
               "every type"),
             f("name", V::Text, "text", "With --objects: only objects whose name contains this text (case ignored)."),
             f("folder", V::Text, "text", "With --objects: only objects whose folder path contains this text (case ignored)."),
             sw("proven", "With --objects: only objects with a proven name."),
             f("limit", V::Number, "N", "With --objects or --fields: the most objects listed; 0 lists all of them.", "1000"),
             sw("guess-names", "With --objects: also try candidate words on unnamed objects. A match is marked name_guess and is not proof."),
             choice("name-source", "combined|schema|name-guess|devtools|strings|word-list",
                    "Where candidate names come from (needs --verify-names or --guess-names).", "combined"),
             f("word-list", V::InFile, "<file>", "Extra candidate words, one per line (with --name-source combined or word-list)."),
             sw("literal-words", "Try the words as written, without their case and separator variants."),
             sw("no-known-names", "Leave out the recovered names that ship with the program: the word sources alone."),
             f("max-name-attempts", V::Number, "N", "With --verify-names: the most candidates tried, from 1 to 32000000.",
               "12000000")}),
        "Give one of --namespaces, --objects and --fields. A name that starts with ~ is the stored code of a name not yet recovered; "
        "# and a number is the uid of an object that stores no name."));
    t.push_back(cmd("skill-search", kInspect, "Find skills by name or by what they do in PvE.",
                    "gw2dat_cli skill-search --dat Gw2.dat --query \"water field\"",
                    {dat(), req(f("query", V::Text, "words", "A name or facts, like burning elementalist.")),
                     f("limit", V::Number, "N", "How many to list. 0 lists all.", "100")}));
    t.push_back(cmd("skill-compare", kInspect, "Compare two skills at level 80 in PvE. See which has each line and which number is higher.",
                    "gw2dat_cli skill-compare --dat Gw2.dat --id 5491,5487",
                    {dat(), req(f("id", V::Text, "N,N", "The two skill ids, with a comma between them."))}));
    t.push_back(notes(
        cmd("skill-facts", kInspect, "The game's own tooltip of a skill, buff, trait or item: every line with its number, in one of five languages and for one game mode.",
            "gw2dat_cli skill-facts --dat Gw2.dat --id 5491,5487 --mode wvw --format text",
            {dat(), req(f("id", V::Text, "N,N", "The ids, with commas between them.")),
             choice("kind", "skill|buff|trait|item", "What the ids are.", "skill"),
             choice("mode", "pve|pvp|wvw|any", "The game mode. A line that is not the same in PvE says so. any: the lines of all modes.", "pve"),
             choice("language", "English|French|German|Spanish|Chinese", "The language of the words.", "English"),
             choice("format", "json|text", "text: as you would read it.", "json"),
             f("power", V::Number, "N", "Your Power, for damage.", "1000"), f("healing", V::Number, "N", "Your Healing Power.", "0"),
             f("condition", V::Number, "N", "Your Condition Damage.", "0"), f("level", V::Number, "N", "Your level.", "80")}),
        "Damage is worked out without a weapon in hand, as the game does outside a fight. A name the archive keeps locked shows as its number."));
    t.push_back(notes(
        cmd("chat-link", kInspect, "What one chat link holds, in words: an item with its skin and upgrades, a build, a wardrobe or travel template, coins, a text and the rest.",
            "gw2dat_cli chat-link --link \"[&AgGqtgDgfQ4AAP9fAAAnYAAA]\" --dat Gw2.dat",
            {req(f("link", V::Text, "link", "The chat link. Put it in quotes.")),
             dat_opt("The archive, for the names. Without it only the numbers show.")}),
        "A link the game made for a locked item or text can carry its key. With --dat the command uses such a key to read that text, and nothing else; it never prints or saves the key."));
    t.push_back(notes(
        cmd("build-link", kInspect, "One build link as JSON: profession, specializations with their traits, skills, pets or legends, and weapons.",
            "gw2dat_cli build-link --link \"[&DQQIOSAmNy15AHkApQGlAawBrAG1ALUA7QDtAC89FSsAAAAAAAAAAAAAAAACIwAyAAA=]\" --dat Gw2.dat",
            {f("link", V::Text, "link", "The build link. Put it in quotes."),
             f("in", V::InFile, "file", "A text file with one link on each line, in place of --link. The answer is a list."),
             dat_opt("The archive, for the names, icons and problems. Without it only the numbers show.")}),
        "problems lists what does not fit together in the build, in words. An empty list means all of it fits."));
    t.push_back(notes(
        cmd("chat-links", kInspect, "Every chat link of the archive's items, skills, recipes, skins, achievements, map points, traits and outfits.",
            "gw2dat_cli chat-links --dat Gw2.dat --kind items --name sword",
            {dat(),
             choice("kind", "items|skills|recipes|skins|achievements|map-points|traits|outfits", "Only the links of this kind.", "every kind"),
             f("name", V::Text, "text", "Only links whose name contains this text (case ignored)."),
             f("limit", V::Number, "N", "The most links listed; 0 lists all of them.", "0")}),
        "Prints one line for each link: the link, its kind, its id, what the game files say about it, and its name. The game may not show some of the links."));
    t.push_back(notes(
        cmd("achievements", kInspect, "Every achievement of the archive, with its tiers, rewards and steps; its categories, titles, masteries and mastery points.",
            "gw2dat_cli achievements --dat Gw2.dat --name dragon",
            {dat(), choice("list", "achievements|categories|titles|masteries|mastery-points", "What to list.", "achievements"),
             f("name", V::Text, "text", "Only those whose name contains this text (case ignored)."),
             f("id", V::Number, "N", "Only the one with this number. For an achievement, its texts too."),
             sw("no-category", "Only achievements that are in no category."),
             sw("count", "Only count them: names that are open or locked, daily ones, those with steps and more.")}),
        "Prints one line for each achievement: number, name, points, marks, categories, icon file, tiers (count:points), rewards, steps and chat link."));
    t.push_back(notes(
        cmd("stories", kInspect, "The game's stories in the order one plays them: seasons, stories, their quests, and what belongs to each quest.",
            "gw2dat_cli stories --dat Gw2.dat --story 9",
            {dat(), choice("list", "quests|stories|seasons", "What to list.", "quests"),
             f("name", V::Text, "TEXT", "Only those with this in their name. Case does not matter."),
             f("id", V::Number, "N", "Only the one with this number. For a quest, its steps, goals, letters, scenes and cutscenes too."),
             f("story", V::Number, "N", "Only the quests of the story with this number."),
             sw("count", "Only count them: how many have a name, a map, a scene, a cutscene, spoken lines, a letter and texts that can be read.")}),
        "Prints one line for each quest: number, name, where the name comes from, story, chapter, place in the story, level, who may play it, the quests "
        "before, the quests after, number of steps and of goals, its own maps, scenes, cutscenes, number of spoken lines, number of letters and picture file."));
    t.push_back(notes(
        cmd("collectibles", kInspect, "Every mount skin, mini, novelty, glider and outfit of the archive, with its icon, models, dyes and chat link.",
            "gw2dat_cli collectibles --dat Gw2.dat --kind mounts --name raptor",
            {dat(), choice("kind", "mounts|minis|novelties|gliders|outfits", "Only this kind.", "every kind"),
             f("name", V::Text, "text", "Only those whose name contains this text (case ignored)."),
             sw("count", "Only count them: how many have a model file, an icon, a name and a chat link.")}),
        "Prints one line for each: kind, id, mount or slot, name, icon file, model files, dyes (dye id:material) and chat link."));
    t.push_back(notes(
        cmd("favorites", kInspect, "Your favorites and collections (Tools > Favorites), and what is in them.",
            "gw2dat_cli favorites --collection Dragons --dat Gw2.dat",
            {f("collection", V::Text, "name", "Only this one, by its name (case ignored). \"Favorites\" are the starred things."),
             f("file", V::InFile, "<favorites.json>", "Another file with favorites, or a shared collection.", "the app's own"),
             dat_opt("Also say which base ID each file has now, or that it is gone.")}),
        "Prints a line with the name and count of each list, then one line for each thing: kind, number, name, note, and with --dat its base ID now or \"gone\". It only reads."));
    t.push_back(notes(
        cmd("gemstore", kInspect, "What the archive knows about the Gem Store: items, packages, story episodes and account upgrades, with what is inside.",
            "gw2dat_cli gemstore --dat Gw2.dat --group gliders",
            {dat(), f("group", V::Text, "group", "Only this group: outfits, armor, gliders, packages and more. A wrong word lists them all."),
             f("name", V::Text, "text", "Only those whose name contains this text (case ignored)."),
             f("id", V::Number, "N", "Only the item with this number, with the shop's own words and what is in it."),
             sw("count", "Only count them: each group, and how many names are open or locked.")}),
        "Prints one line for each: group, number, name, what it unlocks, which of the game's two shops has it, icon file, parts of a package and chat link. "
        "Prices and what is on sale come from the game's server; they are not in the archive."));
    t.push_back(notes(
        cmd("museum", kInspect, "The pieces of the Museum window as JSON, and whether the archive still has each of them.",
            "gw2dat_cli museum --dat Gw2.dat --room test-maps",
            {dat(), f("room", V::Text, "room", "Only this room: test-maps, stand-ins, first-tries, pets, jokes, old-screens or odd-things.")}),
        "Each piece has its room, title, one sentence, kind (map, model or picture), how sure it is (sure, likely or guess) and its file ids. "
        "\"there\" is false when an update took one of its files away; \"missing\" names them."));
    t.push_back(notes(
        cmd("books", kInspect, "The game's in-game books, letters and notes: a list, or one of them as text.",
            "gw2dat_cli books --dat Gw2.dat --id 391",
            {dat(), f("name", V::Text, "text", "Only those whose title contains this text (case ignored)."),
             f("id", V::Number, "N", "Print the book with this number."),
             sw("markdown", "With --id: as the game stores it, with its Markdown marks."),
             sw("count", "Only count them: how many can be read, have a picture, an achievement and an item of the same name.")}),
        "Prints one line for each: number, title, readable or why not, achievement, item of the same name and the item's chat link."));
    t.push_back(notes(
        cmd("one-page", kInspect, "Everything the game files say about one thing: what it is, its looks, sounds and skills, where it comes from and what it is for.",
            "gw2dat_cli one-page --dat Gw2.dat --link \"[&AgGqtgAA]\"",
            {dat(), f("link", V::Text, "link", "The thing's chat link. Put it in quotes."),
             f("type", V::Text, "name", "What the thing is, with --id: a content type's name or number, such as item, creature or quest."),
             f("id", V::Number, "N", "Its number, with --type."),
             f("file-id", V::Id, "N", "A file: what it is and what uses it."),
             f("find", V::Text, "text", "List the things with this name or number."),
             sw("text", "Print plain lines, not JSON."), cmap(), index_db()}),
        "Give one of --link, --type with --id, --file-id and --find. A row with \"guess\" is likely, not proven. "
        "What the game's server decides, such as drops and vendors, is not in the files."));
    t.push_back(online(notes(
        cmd("wiki", kInspect, "Whether a game thing has a page on the official wiki, and which.", "gw2dat_cli wiki --kind item --id 30703",
            {req(choice("kind", "item|skin|skill|trait|achievement|map-point|recipe|outfit|mini|mount-skin|glider|novelty|book|creature|map|quest|story|title|mastery",
                        "What it is.")),
             f("id", V::Id, "N", "Its number in the game. The wiki has those of items, skins, skills, traits, achievements and map points."),
             f("name", V::Text, "text", "Its English name, for the other kinds."),
             f("item", V::Id, "N", "The item that gives it, or that a recipe makes; for a title the achievement that gives it.")}),
        "Asks wiki.guildwars2.com and sends only the number or the name. Prints the page's name and address, or that there is none.")));
    t.push_back(notes(
        cmd("recipes", kInspect, "The crafting recipes of the archive: a list, one as a tree, or what makes an item and what it goes into.",
            "gw2dat_cli recipes --dat Gw2.dat --id 6074 --raw",
            {dat(), f("craft", V::Text, "name", "Only recipes of this craft: weaponsmith, chef, ...", "every craft"),
             f("name", V::Text, "text", "Only those that make something whose name contains this text (case ignored)."),
             f("id", V::Id, "N", "One recipe as a tree, opened down to what no recipe makes."),
             sw("raw", "With --id: all raw materials added up, in place of the tree."),
             f("item", V::Id, "N", "The recipes that make this item, those it goes into and those it teaches."),
             sw("count", "Only count them, by craft.")}),
        "Prints one line for each: id, rating, crafts, what it makes, what goes in, how it is learned and the chat link."));
    t.push_back(notes(
        cmd("dialogs", kInspect, "What people in the game say aloud: a list of the dialogs, or one of them line by line.",
            "gw2dat_cli dialogs --dat Gw2.dat --id 19516",
            {dat(), f("name", V::Text, "text", "Only those with this text in a line, a speaker's name or the folder (case ignored)."),
             f("kind", V::Text, "kind", "Only of this kind: ambient, greeting, battle, event, \"meta event\" or story."),
             f("id", V::Number, "N", "Print the dialog with this number, line by line."),
             f("limit", V::Number, "N", "Stop after this many."),
             sw("readable", "Only those with a line that can be read."),
             sw("count", "Only count them: how many of each kind, and how many lines can be read."),
             f("keys", V::InFile, "<textkeys.csv>", "The captured string keys. Without them the lines are locked."),
             f("textbase", V::InFile, "<strs_textbase.csv>", "The table `text-base` writes, for --keys.")}),
        "Prints one line for each: number, kind, folder, turns, lines, lines that can be read, and the first of these. The windows where you pick an answer are not in the game files."));
    t.push_back(notes(
        cmd("cgraph", kInspect, "The content graph around one object: every object its pointers reach, with string and file slots.",
            "gw2dat_cli cgraph --dat Gw2.dat --content-type 66 --content-id 7562 --depth 2",
            {dat(), index_db(),
             f("content-type", V::Id, "T", "The root object's content type."),
             f("content-id", V::Id, "N", "The root object's data id."),
             f("depth", V::Number, "D", "How many pointer steps to follow.", "3"),
             f("max", V::Number, "N", "The most objects printed.", "300"),
             sw("reverse", "Also list the objects that point at the root (or at each --prefix hit)."),
             f("prefix", V::Text, "P", "Instead of a root: every object with a string slot starting with P (a codename namespace)."),
             f("files", V::Text, "A,B,...", "Instead of a root: every object with one of these file ids in a file slot."),
             f("find", V::Text, "HEX", "Instead of a root: every object whose bytes contain this byte string."),
             f("hex-of", V::Text, "CODENAME", "Instead of a root: the first bytes of the object carrying this string."),
             f("hex-type", V::Id, "T", "Instead of a root: the first bytes of every object of content type T."),
             f("len", V::Number, "N", "How many bytes --hex-of and --hex-type dump.", "64")}),
        "Give --content-type with --content-id, or one of --prefix, --files, --find, --hex-of and --hex-type."));
}

// ------------------------------------------------------------------ extract --

void extract(std::vector<Command>& t) {
    t.push_back(writes(notes(
        cmd("extract", kExtract, "One entry's decompressed bytes, written to a file. The bytes are never changed.",
            "gw2dat_cli extract --dat Gw2.dat --base-id 477426 --out-dir files",
            with_entry({dat()}, {one(3, req(f("out", V::OutFile, "<file>", "The file to write, named as you give it."))),
                                 one(3, req(f("out-dir", V::OutDir, "<dir>", "Write <dir>/<baseId> with the extension that fits the type (.bk2, .mp3, .js, .png, .modl, ...)."))),
                                 sw("convert", "For a packed sound: write the sound file inside it (.mp3 or .ogg) instead of the entry's own bytes."),
                                 tpl_opt()})),
        "The report says what the entry is (type, category, extension), as sniff does. A damaged entry (its checksum is wrong) is an error, and no file is written.")));
    t.push_back(writes(notes(
        cmd("texture", kExtract, "One texture decoded to a PNG.",
            "gw2dat_cli texture --dat Gw2.dat --base-id 46403 --out icon.png",
            with_entry({one(2, req(dat_opt("The archive to read the texture from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed texture on disk, instead of an archive entry.")))},
                       {req(f("out", V::OutFile, "<png>", "The PNG to write.")),
                        f("mip", V::Number, "L", "The mip level to decode.", "0, the largest"),
                        sw("full", "The full-resolution copy, as the Character Ripper bakes it (needs --dat and --file-id)."),
                        sw("map-water", "For a single page of the world map: its alpha painted as the game's water, solid.")},
                       false)),
        "Give --data, or --dat with one of --index, --base-id and --file-id.")));
    t.push_back(writes(cmd("texbatch", kExtract, "Many textures in one archive load: each one's magic, format and size, and optionally a PNG of each.",
                           "gw2dat_cli texbatch --dat Gw2.dat --base-ids ids.txt --mode png --out textures",
                           {dat(), req(f("base-ids", V::InFile, "<file>", "The base ids, one per line.")),
                            choice("mode", "headers|png", "headers prints the facts; png also writes <out>/<baseId>.png.", "headers"),
                            f("out", V::OutDir, "<dir>", "Where the PNGs go (needed with --mode png)."),
                            f("min-dim", V::Number, "N", "Skip PNGs whose largest side is below N pixels.", "0"),
                            f("max-dim", V::Number, "N", "Skip PNGs whose largest side is above N pixels.", "no limit")})));
    t.push_back(writes(cmd("compress", kExtract, "Compresses a file with the archive's Method0, and checks the result by decompressing it.",
                           "gw2dat_cli compress --in model.bin --out model.cmp",
                           {req(f("in", V::InFile, "<file>", "The raw file to compress.")),
                            req(f("out", V::OutFile, "<file>", "The compressed file to write.")),
                            sw("bitstream", "Write the bare Method0 bitstream instead of a CRC-framed entry payload.")})));
    t.push_back(writes(cmd("decompress", kExtract, "Decompresses a CRC-framed Method0 entry payload, as `compress` writes it.",
                           "gw2dat_cli decompress --in model.cmp --out model.bin",
                           {req(f("in", V::InFile, "<file>", "The compressed file.")),
                            req(f("out", V::OutFile, "<file>", "The raw file to write."))})));
    t.push_back(notes(
        cmd("check-decoders", kExtract, "Unpacks entries with every decoder we have and with a slow, simple one, and says whether all bytes are the same.",
            "gw2dat_cli check-decoders --dat Gw2.dat --sample 2000",
            {dat(), one(1, req(file_id("One file, by file id."))), one(1, req(base_id("One entry, by base id."))),
             one(1, req(mft_row())),
             one(1, req(f("base-ids", V::InFile, "<file>", "The base ids to check, one per line."))),
             one(1, req(f("sample", V::Number, "N", "This many entries, spread evenly over the archive."))),
             f("threads", V::Number, "N", "How many entries are checked at once.", "4")}),
        "\"different\" gives the first byte that is not the same; \"damaged\" the entries whose checksum is wrong or that are cut off. The exit code is 1 when either has a row."));
    t.push_back(writes(cmd("encode-texture", kExtract, "Encodes an image (PNG, JPEG...) as an ATEX texture, and reports the error of decoding it back.",
                           "gw2dat_cli encode-texture --in icon.png --out icon.atex --format DXT5",
                           {req(f("in", V::InFile, "<image>", "The image to encode.")),
                            req(f("out", V::OutFile, "<atex>", "The ATEX file to write.")),
                            choice("format", "DXT1|DXT5", "The block format.", "DXT5")})));
}

// ------------------------------------------------------------------- models --

void models(std::vector<Command>& t) {
    t.push_back(writes(notes(
        cmd("model", kModels, "One model's summary (meshes, materials, textures, skeleton, effects), and optionally an OBJ, a glTF or a VRChat folder.",
            "gw2dat_cli model --dat Gw2.dat --file-id 1766522 --template gw2_packfile.json --glb dagger.glb",
            with_entry({one(2, req(dat_opt("The archive to read the model from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed MODL on disk; add --dat and --file-id for the exports."))), tpl()},
                       {f("obj", V::OutFile, "<obj>", "Also write the geometry as an OBJ, for checking."),
                        f("glb", V::OutFile, "<glb>", "Also write the .glb that File > Export glTF (Model) writes."),
                        f("vrchat", V::OutDir, "<dir>", "Also write the VRChat folder (<dir>/model_<fileId>: .glb, .fbx, textures, materials.json)."),
                        f("blender", V::InFile, "<blender.exe>", "The Blender that turns the .glb into an .fbx, with --vrchat.", "the Blender found on this machine"),
                        f("blender-script", V::InFile, "<py>", "The Blender script, with --vrchat.", "the script beside the program"),
                        f("clips", V::Text, "auto|none|basic|all|name,...", "With --vrchat: which animations to keep. basic = idle, walk, run and the like; names match from the start.", "auto: all up to 60 clips, else basic"),
                        sw("blend", "With --vrchat: write the .blend even with more than 150 animations (6 MB each)."), keep_far_copies()},
                       false)),
        "--glb and --vrchat need --dat and the model's file id.")));
    t.push_back(online(writes(notes(
        cmd("model-export", kModels, "One model as a world-export model folder (.glb, materials.json, particles), optionally dyed and with its sounds.",
            "gw2dat_cli model-export --dat Gw2.dat --file-id 1766522 --out-dir out",
            {dat(), req(file_id("The model's file id.")), one(1, req(f("out-dir", V::OutDir, "<dir>", "The folder to write into."))),
             one(1, req(f("unity-project", V::InDir, "<project>", "Write into this Unity project's Assets/Castlemist_Exports instead."))),
             f("unity-name", V::Text, "NAME", "With --unity-project: the export folder's name.", "model_<file id>"),
             sw("replace", "With --unity-project: update Castlemist's earlier export of the same thing in that folder (files you changed stay)."),
             f("blender", V::InFile, "<blender.exe>", "With --unity-project: the Blender that writes the .fbx.", "the Blender found on this machine"),
             f("clips", V::Text, "auto|none|basic|all|name,...", "With --unity-project: which animations to keep. basic = idle, walk, run and the like.", "auto: all up to 60 clips, else basic"),
             f("dyes", V::Text, "c1,c2,c3,c4", "Dye a shader-dyed model (a mount): up to four colour ids, 0 for as authored. Reads the public GW2 API."),
             f("dye-material", V::Text, "NAME", "The dye material the colours are taken for.", "fur"),
             keep_far_copies(),
             sw("sounds", "Also write the model's sound script and audio (needs --template)."),
             f("sound-script", V::FileId, "N", "A sound script the model does not name (a mount skin's own)."),
             f("template", V::Template, "<gw2_packfile.json>", "The struct template for the model and sounds.")}),
        "--dyes goes online (colours from the public GW2 API, no key)."))));
    t.push_back(writes(notes(
        cmd("simple-obj", kModels, "One model as a small .obj without textures, in metres, for the addon RefOBJ.",
            "gw2dat_cli simple-obj --dat Gw2.dat --file-id 2384857 --out gate.obj",
            {dat(), one(1, req(file_id("The model's file id."))),
             one(1, req(f("decoration", V::Number, "N", "A homestead decoration, by its id. Needs the content map."))),
             req(f("out", V::OutFile, "<file.obj>", "The file to write.")),
             f("faces", V::Number, "N", "At most this many triangles, 20 to 50000.", "1000"),
             tpl_opt(), cmap(), index_db()}),
        "RefOBJ looks in the game's folder, under addons\\ReferenceObjects. Copy the file there yourself.")));
    t.push_back(writes(notes(
        cmd("skel", kModels, "A model's skeleton and animation clips, with checks of the decoder against the bind pose.",
            "gw2dat_cli skel --dat Gw2.dat --file-id 1766522 --template gw2_packfile.json --imports",
            with_entry({one(2, req(dat_opt("The archive to read the model from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed MODL on disk."))), tpl()},
                       {sw("imports", "Also load the model's external animation banks and merge their clips (needs --dat)."),
                        f("clip", V::Number, "N", "Which clip to inspect.", "0"),
                        f("anim-out", V::OutFile, "<file>", "Dump the selected clip's raw Granny blob here, and its fixup table to <file>.fixups.")},
                       false)),
        "Give --data, or --dat with one of --index, --base-id and --file-id.")));
    t.push_back(cmd("clips", kModels, "One model's rig and animation clips, by file id (skeleton-only files too).",
                    "gw2dat_cli clips --dat Gw2.dat --file-id 1766522 --material-anims",
                    {dat(), req(file_id("The model's file id.")),
                     sw("placement", "Add each clip's initial placement and accumulation flags."),
                     sw("material-anims", "Add each clip's UV and constant animations, sampled, and each material's bindings.")}));
    t.push_back(writes(notes(
        cmd("animmach", kModels, "An animation machine's graph: every state, its transitions and its actions.",
            "gw2dat_cli animmach --dat Gw2.dat --file-id 184788 --template gw2_packfile.json",
            with_entry({one(2, req(dat_opt("The archive to read the machine from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed machine file on disk."))), tpl()},
                       {f("out", V::OutFile, "<json>", "Write the graph here and print only a short report.", "the graph is printed")}, false)),
        "Give --data, or --dat with one of --index, --base-id and --file-id.")));
    t.push_back(notes(
        cmd("animevents", kModels, "Research: what a clip and a sequence key on a time. A model's clip triggers and properties, an anic's sequence chunks, or a census.",
            "gw2dat_cli animevents --dat Gw2.dat --template gw2_packfile.json --base-id 46273",
            with_entry({dat(), tpl()},
                       {f("limit", V::Number, "N", "How many sequences (anic) or clips (model) to show in full.", "20"),
                        sw("all", "On a model: every clip, also those with no triggers or properties, past --limit."),
                        sw("view", "On a model: the animation viewer's reading of it, timed."),
                        sw("hosts", "On an anic: the viewer's host map (bank and clip files to models), timed."),
                        f("find", V::Number, "<fileId>", "With --hosts: also list the models this file maps to."),
                        sw("scan", "Instead of one entry: count clip triggers over every model with a bank."),
                        f("offset", V::Number, "N", "With --scan: the first MFT row.", "0"),
                        f("count", V::Number, "N", "With --scan: how many rows.", "every row"),
                        f("step", V::Number, "N", "With --scan: take every Nth row.", "1")},
                       false)),
        "Give one of --index, --base-id and --file-id, or --scan."));
    t.push_back(writes(notes(
        cmd("aimik", kModels, "Research: the game's aim settings (which bones turn a head or a spine toward something, and how far) and leg groups; which of them fit a model; or a census.",
            "gw2dat_cli aimik --dat Gw2.dat",
            with_entry({dat(), f("template", V::Template, "<gw2_packfile.json>", "The struct template. A model and --scan need it.")},
                       {sw("scan", "Instead of one entry: count over every model which settings fit and which its clips ask for."),
                        f("offset", V::Number, "N", "With --scan: the first MFT row.", "0"),
                        f("count", V::Number, "N", "With --scan: how many rows.", "every row"),
                        f("step", V::Number, "N", "With --scan: take every Nth row.", "1"),
                        f("out", V::OutFile, "<jsonl>", "With --scan: write a line for each model here.")},
                       false)),
        "With no entry and no --scan it prints the settings.")));
    t.push_back(writes(notes(
        cmd("amat", kModels, "What a shader file (AMAT) holds: its programs, the technique picked, its sampler bindings, and the bytecode.",
            "gw2dat_cli amat --dat Gw2.dat --file-id 13361 --template gw2_packfile.json",
            with_entry({one(2, req(dat_opt("The archive to read the shader file from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed AMAT on disk."))), tpl()},
                       {f("token", V::Number, "T", "A model material's token (`model` prints it), which picks the effect.", "the engine's default token"),
                        f("out-dir", V::OutDir, "<dir>", "Write the picked programs' bytecode here."),
                        sw("dump-all", "Write every program, not only the picked pair (with --out-dir).")},
                       false)),
        "Give --data, or --dat with one of --index, --base-id and --file-id.")));
    t.push_back(cmd("amat-recipe", kModels, "One shader file's facts, the profile derived from them, and the difference from its hand-table row.",
                    "gw2dat_cli amat-recipe --dat Gw2.dat --template gw2_packfile.json --file-id 13361",
                    {dat(), tpl(), req(file_id("The AMAT's file id.")),
                     f("token", V::Number, "T", "A model material's token, which picks the effect.", "the engine's default token")}));
    t.push_back(cmd("modelscan", kModels, "Finds models by their mesh or material names, the textures they use, or their sound script.",
                    "gw2dat_cli modelscan --dat Gw2.dat --template gw2_packfile.json --base-ids models.txt --contains waypoint",
                    {dat(), tpl(), req(f("base-ids", V::InFile, "<file>", "The models to scan: base ids, one per line.")),
                     f("contains", V::Text, "a,b", "Match a mesh or material name holding one of these (case ignored). Needed unless --textures or --sound-scripts is given."),
                     f("textures", V::Text, "A,B", "Match a model whose materials use one of these texture file ids."),
                     f("sound-scripts", V::Text, "A,B", "Match a model whose sound script is one of these file ids.")}));
    t.push_back(cmd("amatscan", kModels, "Finds models that use given shader files (AMAT): one line per matching material.",
                    "gw2dat_cli amatscan --dat Gw2.dat --template gw2_packfile.json --ids models.txt --amats 13361,13362",
                    {dat(), tpl(), req(f("ids", V::InFile, "<file>", "The models to scan: base ids, one per line.")),
                     req(f("amats", V::Text, "A,B", "The AMAT file ids to look for."))}));
}

// --------------------------------------------------------------------- maps --

void maps(std::vector<Command>& t) {
    t.push_back(notes(
        cmd("maps", kMaps, "Every map: its id, map file, name, type and the developers' word for it.",
            "gw2dat_cli maps --dat Gw2.dat --index gw2_index.db --name queensdale",
            {dat(), index_db(), f("name", V::Text, "TEXT", "Only maps whose name or developers' word holds this (case ignored)."),
             f("file-id", V::FileId, "N", "Only the maps that use this map file."),
             choice("lang", "en|fr|de|es|zh", "The language of the names.", "en")}),
        "A map without a name in the archive has a null name. English names are kept in map_names.tsv beside the program."));
    t.push_back(notes(
        cmd("map-markers", kMaps, "The world map's markers: waypoints, vistas, landmarks, special places, hearts, hero points, mastery points, adventures and areas.",
            "gw2dat_cli map-markers --dat Gw2.dat --map-id 15",
            {dat(), f("map-id", V::Number, "N", "Only the map with this id."), f("file-id", V::FileId, "N", "Only the maps that use this map file."),
             sw("routes", "Also the ways of the guide arrows: points, and links between them by their place in the points.")}),
        "Places are in map space (up is -z). Read from the archive alone. A name whose text is locked is left out and says so."));
    t.push_back(writes(notes(
        cmd("world-map", kMaps, "The game's own world map: its floors with their pictures and maps, or a piece of one floor saved as a PNG.",
            "gw2dat_cli world-map --dat Gw2.dat --map-id 18 --zoom 0 --out city.png",
            {dat(), tpl_opt(), f("world", V::Text, "NAME", "Only this world: Tyria, Mists."), f("floor", V::Text, "N", "Only floors with this number, as the game counts them: 1 is the ground."),
             f("map-id", V::Number, "N", "Only floors that show this map, and only this map on them."), sw("maps", "Also list the maps of every floor."),
             f("out", V::OutFile, "<png>", "Write a picture of the first floor that fits, not the list."),
             f("zoom", V::Number, "N", "The picture's zoom step in the game: 0 is close, 3 is far.", "3"),
             f("at", V::Text, "L,T,R,B", "The piece to draw, in units of the world map (continent units in the web API)."),
             sw("no-insides", "Leave out the insides of buildings (zoom 0 and 1 show them)."), sw("borders", "Draw the borders of maps and areas."),
             sw("shapes", "Draw where the maps have floors and buildings (needs the template).")}),
        "Read from the archive alone. The land shows with the game's own water; names and markers are not in the picture (map-markers has them).")));
    t.push_back(notes(
        cmd("map-pictures", kMaps, "The game's paged pictures (PIMG) and what each is: the world map's floors, the insides of buildings, the terrain's paint.",
            "gw2dat_cli map-pictures --dat Gw2.dat --name \"Divinity's Reach\"",
            {dat(), tpl_opt(), f("name", V::Text, "TEXT", "Only pictures whose name holds this (case ignored).")}),
        "Read from the archive alone. The template is needed for the terrain's pictures only."));
    t.push_back(writes(notes(
        cmd("map-picture", kMaps, "One paged picture (PIMG) saved as a PNG: a floor of the world map with the game's water, a building's inside, a terrain's paint.",
            "gw2dat_cli map-picture --dat Gw2.dat --file-id 100054 --out tyria.png",
            {dat(), req(file_id("The picture's file id.")), req(f("out", V::OutFile, "<png>", "The PNG to write.")), tpl_opt(),
             f("max-side", V::Number, "N", "The longest side at most, in pixels (16 to 16384).", "2048"),
             sw("as-stored", "The stored colours without the water, solid."),
             sw("full", "Every page, also a plain border the picture leaves out otherwise.")}),
        "On a floor's picture the alpha is the depth of the water, not see-through. `texture` writes a single page as stored, or painted with --map-water.")));
    t.push_back(notes(
        cmd("map", kMaps, "A map file's props, terrain, collision and zones: counts, bounds and the placed models.",
            "gw2dat_cli map --dat Gw2.dat --file-id 192711 --template gw2_packfile.json",
            with_entry({one(2, req(dat_opt("The archive to read the map from."))),
                        one(2, req(f("data", V::InFile, "<bin>", "A decompressed map file on disk."))), tpl()},
                       {sw("models", "Add every prop model id, sorted (a map's fingerprint).")}, false)),
        "Give --data, or --dat with one of --index, --base-id and --file-id."));
    const auto state = [&](const char* what) {
        return f("state", V::Text, "normal|all|NAME[=STATE],...", what, "normal");
    };
    t.push_back(notes(
        cmd("map-states", kMaps, "What comes and goes on a map: festivals, versions of its buildings, things and lamps that are on or off.",
            "gw2dat_cli map-states --dat Gw2.dat --file-id 191000 --template gw2_packfile.json",
            {dat(), req(file_id("The map's file id.")), tpl(), state("What is there now, and counted: a normal day, all of it, or rows by name or code.")}),
        "A name on top of a normal day: --state halloween, or --state \"building 1=2,G2iza.sO5Pp=on\". A state is its name or its number from 1."));
    t.push_back(writes(notes(
        cmd("map-changes", kMaps, "What is another on a map: props that are new, gone, moved or swapped, higher or lower ground, zones, water and markers.",
            "gw2dat_cli map-changes --dat Gw2.dat --old-dat D:\\old\\Gw2.dat --file-id 191000 --template gw2_packfile.json --text",
            {dat(), req(file_id("The map's file id.")), tpl(),
             one(1, req(f("old-dat", V::Dat, "<old Gw2.dat>", "Compare with the same map in this older Gw2.dat."))),
             one(1, req(f("old-map", V::FileId, "N", "Compare with this other map of the same Gw2.dat."))),
             one(1, req(f("index", V::IndexDb, "<gw2_index.db>", "Compare with the notes beside this index (map-notes), from before the last game update."))),
             f("before", V::Number, "N", "With --index: which earlier version, from the \"versions\" list; 1 is the oldest.", "the newest"),
             f("cmap", V::InFile, "<content_map.bin>", "Name the models from this content map."),
             sw("text", "Print a readable list, one line for each change, in place of JSON."),
             f("out", V::OutFile, "<changes.json>", "Write the list here.", "the list is printed")}),
        "The biggest change comes first. A prop that only got another number, or a new file of the same shape, is no change.")));
    t.push_back(writes(notes(
        cmd("map-notes", kMaps, "Writes down what every map is like, in a small file beside the index, so that map-changes and the app can compare after the next game update.",
            "gw2dat_cli map-notes --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
            {dat(), req(f("index", V::IndexDb, "<gw2_index.db>", "The index of this Gw2.dat. The notes go to <index>.mapnotes.db.")), tpl()}),
        "The app does the same in the background. Only maps whose files changed are read again.")));
    t.push_back(writes(cmd("world", kMaps, "A whole map as one scene (terrain, props, collision, water, sky): a summary, with a warning for every chunk nothing reads.",
                           "gw2dat_cli world --dat Gw2.dat --file-id 192711 --template gw2_packfile.json --out summary.json",
                           {dat(), req(file_id("The map's file id.")), tpl(),
                            f("out", V::OutFile, "<json>", "Also write the summary here."),
                            state("What is on the map: a normal day, all of it, or rows of map-states. Give what world-export got: the props' numbers go by it."),
                            sw("model-ids", "Add every distinct prop model's file id."),
                            f("props", V::Text, "A,B", "Add every placement of these prop models: index, matrix and the clip each plays."),
                            sw("env-presets", "Add every lighting preset (day, night, alternate) as the export's manifest would write it."),
                            sw("particle-fields", "Add the environment's ambient particle fields and cutouts, the map's and its zones'."),
                            sw("scatter-water-test", "Load the water before the zone scatter, so the scatter's water test runs (unproven).")})));
    t.push_back(writes(notes(
        cmd("world-export", kMaps, "A whole map for Unity or Blender: one .glb, or the cell folder (manifest, cells, models, foliage, terrain tiles, sky).",
            "gw2dat_cli world-export --dat Gw2.dat --file-id 1151420 --template gw2_packfile.json --out-dir C:\\cm\\sv",
            {dat(), req(file_id("The map's file id.")), tpl(),
             one(1, req(f("out-dir", V::OutDir, "<dir>", "Write the export folder here. Keep the path short."))),
             one(1, req(f("out", V::OutFile, "<file.glb>", "Write the map as one .glb instead. A placement's own colour, textures and hidden parts are only in the folder."))),
             one(1, req(f("unity-project", V::InDir, "<project>", "Write into this Unity project's Assets/Castlemist_Exports instead."))),
             f("unity-name", V::Text, "NAME", "With --unity-project: the name after map_<id>_<the map's name>_.", "World"),
             sw("overwrite", "Folder: allow writing into a folder that already holds an export."),
             state("What is on the map: a normal day, all the file holds (every festival at once), or rows of map-states."),
             f("region", V::Text, "x0,y0,x1,y1", "Only this piece of the map: two corners in the map's own numbers (x east, y north, 39.37 to a meter).", "the whole map"),
             f("around", V::Text, "x,y,size", "Only a square piece of the map: its middle and the length of a side, in the map's own numbers."),
             sw("keep-place", "With --region or --around: leave the piece where it is in the map. Without it, its middle moves to 0, 0."),
             f("region-chunks", V::Text, "cx0,cy0,cx1,cy1", "Folder: only these terrain chunks (inclusive chunk coordinates), widened to whole cells.", "the whole map"),
             choice("foliage", "off|colliders|all", "Folder: which zone foliage records are written.", "all"),
             sw("no-unity-terrain", "Folder: leave out the terrain/ tiles the Unity importer's Terrain mode builds from."),
             sw("no-ground-layers", "Folder: leave out the painted ground layers (terrain-splats~/) that MicroSplat ground in Unity is built from."),
             sw("no-sky", "Folder: leave out the sky."),
             sw("sky-approx", "Folder: bake the approximate sky too (unproven inputs)."),
             sw("stars-3d", "Folder: leave the stars out of the sky pictures; Import World in Unity then builds a real star dome."),
             sw("no-collision", "Folder: leave out the collision meshes."),
             sw("no-sounds", "Folder: leave out the models' sound scripts and audio."),
             sw("no-map-sounds", "Folder: leave out the prop and weather sounds."),
             sw("no-fbx", "Folder: skip the Blender step that turns every .glb into an .fbx."),
             f("blender", V::InFile, "<blender.exe>", "Folder: the Blender for the FBX step.", "the Blender found on this machine"),
             f("texels-per-chunk", V::Number, "N", "Folder: terrain texels per chunk: 64, 128, 256, 512 or 1024.", "256"),
             f("max-texture", V::Number, "N", "Folder: the largest texture side written, a power of two from 64 to 4096.", "512"),
             f("cell-max-chunks", V::Number, "N", "Folder: the most terrain chunks in one cell.", "the exporter's cell budget"),
             f("cell-max-tris", V::Number, "N", "Folder: the most triangles in one cell.", "the exporter's cell budget"),
             f("cell-max-texture-mb", V::Number, "MB", "Folder: the most texture megabytes in one cell.", "the exporter's cell budget"),
             f("threads", V::Number, "N", "How many models are built at once.", "one per processor"),
             f("api-map-id", V::Text, "ID,ID", "Folder: GW2 API map ids added to the manifest's map.apiMapIds."),
             f("audio-settings", V::FileId, "N", "Folder: the global audio settings file the music comes from; 0 for no music.", "184774"),
             sw("no-map-def", "Folder: skip reading the map's content object (about 30 seconds: every content pack)."),
             sw("scatter-water-test", "Load the water before the zone scatter, so the scatter's water test runs (unproven)."),
             f("homestead", V::InFile, "<layout.xml>", "Place a homestead decoration layout (the game's Decorations export) on the map."),
             sw("homestead-only", "Write only the homestead decorations, for an existing export of the same map."),
             f("homestead-name", V::Text, "NAME", "Folder: the layout's name in homestead.json.", "the layout file's name"),
             sw("materials-only", "Folder: write only the models' materials.json and textures, to refresh the export --materials-target names."),
             f("materials-target", V::InDir, "<dir>", "The existing export whose materials --materials-only re-exports (read only)."),
             sw("derived-profiles", "Folder: apply the derived shader-profile fields to materials on the default profile."),
             cmap(), index_db(),
             sw("no-terrain", "Single .glb: leave out the terrain."),
             sw("no-props", "Single .glb: leave out the props."),
             sw("collision", "Single .glb: add the collision meshes."),
             sw("no-textures", "Single .glb: leave out the textures."),
             sw("animations", "Single .glb: keep the props' animations."),
             f("scale", V::Number, "S", "Single .glb: scale of the root node.", "the exporter's default")}),
        "Give exactly one of --out-dir and --out. A full map takes minutes to hours and many gigabytes.")));
    t.push_back(writes(cmd("world-fbx", kMaps, "The Blender step of a world export alone: every .glb of the folder to an .fbx.",
                           "gw2dat_cli world-fbx --dir C:\\cm\\sv",
                           {req(f("dir", V::OutDir, "<exportDir>", "The world export folder to convert in place.")),
                            f("blender", V::InFile, "<blender.exe>", "The Blender to use.", "the Blender found on this machine")})));
    t.push_back(writes(cmd("terrain-splats", kMaps, "A map's terrain painting alone: tiling ground layers and per-tile blend weights.",
                           "gw2dat_cli terrain-splats --dat Gw2.dat --file-id 1151420 --template gw2_packfile.json --out-dir splats",
                           {dat(), req(file_id("The map's file id.")), tpl(), req(f("out-dir", V::OutDir, "<dir>", "The folder to write into.")),
                            f("region", V::Text, "x0,y0,x1,y1", "Only this piece of the map: two corners in the map's own numbers.", "the whole map"),
                            f("around", V::Text, "x,y,size", "Only a square piece of the map: its middle and the length of a side."),
                            sw("keep-place", "With --region or --around: leave the piece where it is in the map."),
                            f("texels-per-chunk", V::Number, "N", "Weight texels per chunk: a power of two from 32 to 512.", "128"),
                            f("max-texture", V::Number, "N", "The largest layer texture side, a power of two from 64 to 4096.", "1024")})));
    t.push_back(writes(cmd("skybox", kMaps, "A map's sky as Unity skybox images: an equirect, six cube faces and sky.json.",
                           "gw2dat_cli skybox --dat Gw2.dat --file-id 187611 --template gw2_packfile.json --out skies",
                           {dat(), req(file_id("The map's file id.")), tpl(),
                            req(f("out", V::OutDir, "<dir>", "The folder the sky's own folder goes into.")),
                            f("name", V::Text, "NAME", "The sky's folder name inside --out.", "map_<fileId>"),
                            f("size", V::Number, "PX", "Pixels per side of the baked cube faces.", "1024"),
                            f("equirect", V::Number, "PX", "Width of the baked equirect (its height is half).", "4096"),
                            sw("approx", "Bake the approximate sky (labelled so in sky.json)."),
                            sw("no-stars", "Leave the stars out of the baked pictures, for a star dome made with star-field --out."),
                            sw("no-haze", "With --approx: leave out the haze."),
                            f("card-opacity", V::Number, "X", "With --approx: opacity of the sky cards.", "1"),
                            choice("ground", "black|white|skirt|mirror", "What fills the sky below the horizon.", "the exporter's default"),
                            f("ground-fade", V::Number, "DEG", "Degrees over which the ground fill fades in, 0 to 90.", "10")})));
    t.push_back(writes(cmd("star-field", kMaps, "A sky's star field: scale, atlas texture, azimuth and elevation ranges, and every star.",
                           "gw2dat_cli star-field --dat Gw2.dat --file-id 187544 --out stars.glb",
                           with_entry({dat(), f("out", V::OutFile, "<file.glb>",
                                                "Also save the stars as a 3D model: a dome of 100 m around you, north is north.")}))));
    t.push_back(cmd("collision-manifest", kMaps, "The collision manifests: original asset paths and the collision file ids they name.",
                    "gw2dat_cli collision-manifest --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), req(f("index", V::IndexDb, "<gw2_index.db>", "A complete index of this archive.")), tpl()}));
}

// ---------------------------------------------------------------------- npc --

void npc(std::vector<Command>& t) {
    const auto npc_common = [](std::vector<Flag> v) {
        for (Flag x : {cmap(), npc_cache(), index_db()}) v.push_back(x);
        return v;
    };
    t.push_back(cmd("npc-list", kNpc, "The NPC catalogue, filtered by body model or race.",
                    "gw2dat_cli npc-list --dat Gw2.dat --race charr --limit 20",
                    npc_common({dat_opt("The archive, for building a missing catalogue."),
                                f("model", V::FileId, "F", "Only NPCs whose body is this model."),
                                f("race", V::Text, "R", "Only NPCs of this race: charr for both sexes, charrmale for one."),
                                f("limit", V::Number, "N", "The most NPCs listed.", "100")})));
    t.push_back(cmd("npc-show", kNpc, "One NPC: its record, its body model's animation clips and its look mapped onto the Character Ripper's inputs.",
                    "gw2dat_cli npc-show --dat Gw2.dat --id 12345",
                    npc_common({req(f("id", V::Id, "N", "The NPC's id.")), dat_opt("The archive; without it the clips and the look are left out."),
                                f("look", V::Number, "N", "Which of the NPC's looks to map.", "0")})));
    t.push_back(writes(cmd("npc-export", kNpc, "One NPC as files: body.glb (a race-body NPC dressed from its look), its weapons and manifest.json.",
                           "gw2dat_cli npc-export --dat Gw2.dat --id 12345 --out-dir npc_12345",
                           npc_common({req(f("id", V::Id, "N", "The NPC's id.")), dat(),
                                       req(f("out-dir", V::OutDir, "<dir>", "The folder to write into.")),
                                       f("look", V::Number, "N", "Which of the NPC's looks dresses a race body.", "0"),
                                       sw("hide-under-armor", "A race body: leave out the body and hair that armor covers in game."),
                                       keep_far_copies()}))));
    t.push_back(cmd("npc-model", kNpc, "What the NPC catalogue's Open model shows: the body model, or a race body dressed from a look.",
                    "gw2dat_cli npc-model --dat Gw2.dat --id 12345",
                    npc_common({req(f("id", V::Id, "N", "The NPC's id.")), dat(), f("look", V::Number, "N", "Which of the NPC's looks.", "0")})));
    t.push_back(writes(cmd("npc-folder", kNpc, "One NPC's body as a world-export model folder, which the Unity world importer reads unchanged.",
                           "gw2dat_cli npc-folder --dat Gw2.dat --id 12345 --out npc_12345",
                           npc_common({req(f("id", V::Id, "N", "The NPC's id.")), dat(),
                                       one(1, req(f("out", V::OutDir, "<dir>", "The folder; the model goes to <dir>/models/<model>/."))),
                                       one(1, req(f("unity-project", V::InDir, "<project>", "Write the model folder into this Unity project's Assets/Castlemist_Exports/NPCs/<name>/, with its .fbx."))),
                                       f("unity-name", V::Text, "NAME", "With --unity-project: the export folder's name.", "<id>_<codename>"),
                                       sw("replace", "With --unity-project: update Castlemist's earlier export of the same thing in that folder (files you changed stay)."),
                                       sw("no-fbx", "With --unity-project: skip the .fbx."),
                                       f("look", V::Number, "K", "Which of the NPC's looks dresses a race body.", "0"), tpl_opt(),
                                       sw("hide-under-armor", "A race body: leave out the body and hair that armor covers in game."),
                                       keep_far_copies(),
                                       sw("fbx", "Also turn the .glb into an .fbx with Blender."),
                                       f("blender", V::InFile, "<blender.exe>", "The Blender for --fbx.", "the Blender found on this machine")}))));
    t.push_back(online(cmd("npc-names", kNpc, "Names the catalogue's minipets from the public GW2 API and saves the catalogue again.",
                           "gw2dat_cli npc-names --dat Gw2.dat",
                           npc_common({dat_opt("The archive, for building a missing catalogue.")}))));
    t.push_back(cmd("npc-anim-scan", kNpc, "For every distinct NPC body model: its animation-bank imports, external skeleton, joint count and textures.",
                    "gw2dat_cli npc-anim-scan --dat Gw2.dat", npc_common({dat(), tpl_opt()})));

    {
        Command c = cmd("character", kNpc, "Lists an account's characters, or resolves one character's equipment to a manifest.",
                        "gw2dat_cli character --key-name main --character \"Name\" --dat Gw2.dat --out m.json",
                        {f("key-name", V::Text, "NAME", "A key saved in the protected key store (the Character Ripper saves them).",
                           "the key in GW2_API_KEY"),
                         f("key-stdin", V::Secret, "", "Read the key from the first line of standard input."),
                         f("key", V::Secret, "KEY", "The key itself. It works, but warns: other programs can read a command line."),
                         f("character", V::Text, "NAME", "The character to resolve.", "the account's characters are listed"),
                         f("tab", V::Number, "N", "Which equipment tab.", "the active tab"),
                         f("out", V::OutFile, "<json>", "Write the manifest here."),
                         sw("plain-keys", "Read the plain api_keys.json instead of the protected store."),
                         sw("no-guild-emblem", "Do not ask for the guild's emblem when the character wears guild gear."),
                         dat_opt("The archive, for the infusion the character wears and for a missing content map."), cmap(), index_db()});
        c.online = true;
        c.writes = true;
        c.notes = "Goes online, to api.guildwars2.com only. --key-stdin and --key are not offered here: use --key-name.";
        t.push_back(c);
    }
    t.push_back(writes(cmd("keys", kNpc, "Where the saved API keys are, and their names (never a key). Moves a plain api_keys.json into the protected store.",
                           "gw2dat_cli keys",
                           {sw("delete-plain", "Delete the plain api_keys.json (no backup), once the protected store holds all of its keys."),
                            sw("plain-keys", "Look at the plain api_keys.json instead of the protected store.")})));
    {
        std::vector<Flag> v = {req(f("manifest", V::InFile, "<json>", "The manifest `character` writes.")), dat(),
                               req(f("out", V::OutDir, "<dir>", "The folder to write into."))};
        outfit_flags(v);
        v.push_back(cmap());
        v.push_back(index_db());
        v.push_back(keep_far_copies());
        t.push_back(writes(cmd("character-export", kNpc, "One .glb per equipped piece on the race's model, dyes baked, with a report.",
                           "gw2dat_cli character-export --manifest m.json --dat Gw2.dat --out pieces", std::move(v))));
    }
    {
        std::vector<Flag> v = {req(f("manifest", V::InFile, "<json>", "The manifest `character` writes.")), dat(),
                               req(f("out", V::OutDir, "<dir | file.glb>", "A folder for body.glb and one file per piece; with --combined, the .glb to write.")),
                               sw("combined", "One .glb with everything on one skeleton."),
                               sw("hide-under-armor", "With --combined: leave out the body and hair that armor covers in game."),
                               choice("weapons", "stowed|hands|none", "Where the weapons go.", "the exporter's default"),
                               f("back-parts", V::Text, "a,b", "Keep these parts of the back item, which the game hides while it is worn. The output lists them as back_parts."),
                               sw("metres", "Write in metres instead of game units."),
                               sw("aquatic", "Use the aquatic (underwater) equipment."),
                               sw("no-look", "Ignore the character's saved look."),
                               sw("no-morphs", "Leave out the face morph targets."),
                               sw("animations", "Carry the race's animation clips (needs --combined)."),
                               f("clips", V::Text, "all|locomotion|prefix,...", "Which clips --animations keeps.", "all"),
                               f("stance", V::Text, "u,w,g", "The stances whose locomotion clips are planned.", "u"),
                               sw("research", "One combined .glb with the rig as the archive has it, and <out>.research.json beside it."),
                               sw("record-identity", "With --research: also record the character's names and the files' base names.")};
        look_flags(v);
        outfit_flags(v);
        v.push_back(cmap());
        v.push_back(index_db());
        t.push_back(writes(notes(cmd("character-assemble", kNpc, "A character's body and pieces on one skeleton, with the saved look applied.",
                                     "gw2dat_cli character-assemble --manifest m.json --dat Gw2.dat --combined --out char.glb", std::move(v)),
                                 "The look flags override the saved look for this run only.")));
    }
    {
        std::vector<Flag> v = {dat(), tpl_opt(), one(1, req(file_id("The model to print."))),
                               one(1, req(f("manifest", V::InFile, "<json>", "The character to print: the manifest `character` writes."))),
                               req(f("out", V::OutFile, "<file.stl>", "The file to write: binary, in millimetres, Z up.")),
                               f("height", V::Number, "MM", "How tall the model is, without its stand.", "its longest side becomes 150 mm"),
                               choice("turn", "none|upright|other-end", "Stand something that lies, as a sword, on one end or the other.", "none"),
                               choice("printer", "resin|filament", "Sets the smallest wall: 0.8 or 1.2 mm.", "resin"),
                               f("wall", V::Number, "MM", "The smallest wall: thinner parts are made this thick.", "the printer's"),
                               f("detail", V::Number, "MM", "The finest detail. Smaller takes more time and memory.", "a fifth of the wall"),
                               choice("stand", "none|round|square", "A stand under the model.", "none"),
                               f("stand-height", V::Number, "MM", "How high the stand is.", "3"),
                               f("stand-size", V::Number, "MM", "How wide the stand is.", "as wide as the feet need"),
                               choice("loose", "join|drop|keep", "Pieces that touch nothing: join them with a pin, leave them out, or keep them loose.", "join"),
                               choice("see-through", "auto|leave-out|solid|separate", "Veils, glass, ghosts: leave them out, make them solid, or put them in a second file, <name>-separate.stl. auto makes them solid, but leaves out a veil over a face and gives glass with something inside its own file.", "auto"),
                               choice("glow", "leave-out|solid|separate", "The same for flames, auras and other glowing parts.", "solid"),
                               f("gap", V::Number, "MM", "With separate: the room between the two files.", "0.1"),
                               f("clip", V::Text, "NAME", "Print this move's pose instead of the rest pose.", "the rest pose"),
                               f("time", V::Number, "S", "With --clip: this many seconds into the move.", "0"),
                               choice("weapons", "stowed|hands|none", "With --manifest: where the weapons go.", "stowed"),
                               sw("no-look", "With --manifest: ignore the character's saved look."),
                               sw("no-morphs", "With --manifest: leave the face sliders out."),
                               f("threads", V::Number, "N", "How many threads work on it.", "most of the processor")};
        look_flags(v);
        outfit_flags(v);
        v.push_back(cmap());
        v.push_back(index_db());
        t.push_back(writes(notes(cmd("print-stl", kNpc, "A model or a character as one closed .stl for a 3D printer, with walls it can print.",
                                     "gw2dat_cli print-stl --file-id 57683 --dat Gw2.dat --height 80 --stand round --out chair.stl", std::move(v)),
                                 "Give one of --file-id and --manifest. The answer lists the size, the smallest wall, what was left out and what to know.")));
    }
    t.push_back(writes(cmd("character-vrchat", kNpc, "A VRChat avatar: one combined model in metres with humanoid bone names, face keys and visemes, as .glb and .fbx.",
                           "gw2dat_cli character-vrchat --manifest m.json --dat Gw2.dat --out avatar",
                           {req(f("manifest", V::InFile, "<json>", "The manifest `character` writes.")), dat(),
                            dress(), dress_file(), infusion(), outfit(), no_outfit_helm(),
                            one(1, req(f("out", V::OutDir, "<dir>", "The folder to write into."))),
                            one(1, req(f("unity-project", V::InDir, "<project>", "Write into this Unity project's Assets/Castlemist_Exports/Avatars/<name>/ instead, with the GW2 moves (.animator.json)."))),
                            f("unity-name", V::Text, "NAME", "With --unity-project: the export folder's name.", "the character's name"),
                            sw("replace", "With --unity-project: update Castlemist's earlier export of the same thing in that folder (files you changed stay)."),
                            choice("weapons", "stowed|hands|none", "Where the weapons go.", "none"),
                            f("blender", V::InFile, "<blender.exe>", "The Blender that writes the .fbx.", "the Blender found on this machine"),
                            sw("animator", "Also the race's GW2 locomotion clips and <name>.animator.json for Unity."),
                            f("stance", V::Text, "u,w,g", "With --animator: the stances planned.", "u"),
                            f("extra-clips", V::Text, "a,b", "With --animator: more clips, by name prefix."),
                            f("back-parts", V::Text, "a,b", "Keep these parts of the back item, which the game hides while it is worn. The output lists them as back_parts."), cmap(), index_db()})));
    t.push_back(cmd("look-options", kNpc, "What a race can look like: face and hair style counts, its skin and hair palettes, and the infusions that show on it.",
                    "gw2dat_cli look-options --race human --gender female --dat Gw2.dat",
                    {req(f("race", V::Text, "R", "The race.")), req(f("gender", V::Text, "G", "male or female.")), dat(), cmap(), index_db()}));
    {
        std::vector<Flag> v = {req(f("character", V::Text, "NAME", "The character whose look is saved.")),
                               sw("remove", "Forget the character's saved look.")};
        look_flags(v);
        t.push_back(writes(notes(cmd("look-set", kNpc, "Saves the look character-assemble applies to a character.",
                                     "gw2dat_cli look-set --character \"Name\" --face 3 --hair 12", std::move(v)),
                                 "Writes character_looks.json. A field not given keeps its saved value.")));
    }
    t.push_back(writes(cmd("look-thumbs", kNpc, "Picker thumbnails of a look part, as PNGs and one contact sheet.",
                           "gw2dat_cli look-thumbs --manifest m.json --dat Gw2.dat --kind hair --out thumbs",
                           {req(f("manifest", V::InFile, "<json>", "The manifest `character` writes.")), dat(),
                            req(choice("kind", "face|hair|ears|pattern", "Which part.")),
                            req(f("out", V::OutDir, "<dir>", "The folder to write into.")),
                            f("size", V::Number, "PX", "Thumbnail size.", "128"), cmap(), index_db()})));
    t.push_back(cmd("composite-types", kNpc, "A race's appearance entries by piece type: token, meshes and textures.",
                    "gw2dat_cli composite-types --race human --gender female --dat Gw2.dat --type 6",
                    {req(f("race", V::Text, "R", "The race.")), req(f("gender", V::Text, "G", "male or female.")), dat(),
                     f("type", V::Number, "N", "Only this piece type (5 face, 6 hair, 7 ears, 8-14 armour).", "every type")}));
    t.push_back(cmd("composite-colors", kNpc, "Research: every variant colour of a race as raw byte tuples, labelled by role.",
                    "gw2dat_cli composite-colors --race human --gender female --dat Gw2.dat",
                    {req(f("race", V::Text, "R", "The race.")), req(f("gender", V::Text, "G", "male or female.")), dat()}));
    t.push_back(cmd("composite-find", kNpc, "Finds appearance entries by name, in every race.",
                    "gw2dat_cli composite-find --dat Gw2.dat --name madprince*",
                    {dat(), req(f("name", V::Text, "NAME", "The name; a trailing * matches every name starting with it."))}));
    t.push_back(notes(cmd("armor-sets", kNpc, "The game's armor sets: full sets, partial sets and town clothes, and how each one was found.",
                          "gw2dat_cli armor-sets --dat Gw2.dat --index gw2_index.db --weight heavy --complete",
                          {dat_opt("The archive, for building a missing content map and for --races."),
                           choice("weight", "light|medium|heavy|clothing", "Only this weight.", "every weight"),
                           sw("complete", "Only sets with all six pieces."),
                           f("filter", V::Text, "TEXT", "Only sets whose name, code or piece names hold this text."),
                           f("min-pieces", V::Number, "N", "The fewest pieces a listed set has; 1 lists single pieces too.", "3"),
                           choice("found", "name|internal|box|list|achievement", "Only sets found this way.", "any way"),
                           f("set", V::Text, "KEY", "One set, by its key or its name (with --weight), with its pieces, alternates and names."),
                           sw("pieces", "List every set's pieces and alternates."),
                           sw("races", "Also say which races have every piece (needs --dat)."),
                           f("names", V::InFile, "<content_names.tsv>", "The game names.", "content_names.tsv beside the exe"),
                           cmap(), index_db()}),
                      "Sets are found by name, by the game's internal piece names, and by armor boxes, unlock lists and achievement rewards. "
                      "Without game names, sets show their internal code. "
                      "\"also_in\" is the same set in another weight; \"same_box\" is a set that only shares a box or list with it. "
                      "A set key carries its weight: --weight with a key of another weight is an error."));
    t.push_back(writes(notes(cmd("armor-set-export", kNpc, "One armor set on a race body, as one .glb, a file per piece, or a VRChat avatar.",
                                 "gw2dat_cli armor-set-export --set dragon.h --race human --gender male --dat Gw2.dat --index gw2_index.db --glb draconic.glb",
                                 {req(f("set", V::Text, "KEY", "The set, by its key (armor-sets lists them) or one of its names.")),
                                  choice("weight", "light|medium|heavy|clothing", "With a name: which weight.", "the heaviest"),
                                  f("variant", V::Text, "NAME", "For a set with several names: wear this one, such as Sheepskin.",
                                    "the name given as --set, else the one made for the race"),
                                  req(choice("race", "asura|charr|human|norn|sylvari", "The race that wears it.")),
                                  req(choice("gender", "male|female", "The gender.")), dat(),
                                  one(1, req(f("glb", V::OutFile, "<file.glb>", "Write the whole character as one .glb."))),
                                  one(1, req(f("pieces", V::OutDir, "<dir>", "Write body.glb and one .glb per piece."))),
                                  one(1, req(f("vrchat", V::OutDir, "<dir>", "Write a VRChat avatar (.glb, and .fbx with Blender)."))),
                                  f("physique", V::Number, "N", "Body type.", "the look's, else as the models come"),
                                  f("dye", V::Text, "a,b,c,d", "One dye colour id per channel, for every piece.", "each piece's default dyes"),
                                  choice("dye-material", "auto|cloth|leather|metal|fur", "With --dye: the material the dyes are for.",
                                         "auto: what each piece is made of"),
                                  f("piece", V::Text, "Slot=skin,...", "Wear another of a slot's pieces, such as Coat=10707."),
                                  sw("aquatic", "Also the aquatic helm, as a piece of its own (with --pieces)."),
                                  f("look-of", V::Text, "NAME", "Use this character's saved look for the body.", "the race's first face and hair"),
                                  f("looks", V::InFile, "<json>", "With --look-of: the saved looks file.", "character_looks.json"),
                                  f("blender", V::InFile, "<blender.exe>", "With --vrchat: the Blender that writes the .fbx.", "the Blender found on this machine"),
                                  f("names", V::InFile, "<content_names.tsv>", "The game names.", "content_names.tsv beside the exe"),
                                  tpl_opt(), cmap(), index_db()}),
                             "A piece the race has no model for is left off and listed under \"missing\". "
                             "The body under the armor stays in the file, as meshes of its own (Body_Chest, Undergarment_Top, ...) on their own UV tile. "
                             "A viewer without UV discard shows that skin through the armor: hide those meshes there.")));
}

// --------------------------------------------------------------------- text --

void text(std::vector<Command>& t) {
    t.push_back(writes(cmd("text-base", kText, "The text manifest as \"fileId,baseTextId\" rows, the table the string decryption works with.",
                           "gw2dat_cli text-base --dat Gw2.dat --out strs_textbase.csv",
                           {dat(), req(f("out", V::OutFile, "<csv>", "The CSV to write.")),
                            f("file-id", V::FileId, "N", "The text manifest's file id.", "110865"),
                            f("lang", V::Text, "NAME", "The language whose files are listed.", "English")})));
    t.push_back(writes(cmd("text-voices", kText, "The text-to-voice table as \"textId,voiceId\" rows.",
                           "gw2dat_cli text-voices --dat Gw2.dat --out voices.csv",
                           {dat(), req(f("out", V::OutFile, "<csv>", "The CSV to write.")),
                            f("file-id", V::FileId, "N", "The voice table's file id.", "198300")})));
    t.push_back(cmd("text-lines", kText, "For every captured text id: its voice id and its decrypted English text.",
                    "gw2dat_cli text-lines --dat Gw2.dat --keys textkeys.csv --textbase strs_textbase.csv --around 2",
                    {dat(), req(f("keys", V::InFile, "<textkeys.csv>", "The captured string keys.")),
                     req(f("textbase", V::InFile, "<strs_textbase.csv>", "The table `text-base` writes.")),
                     f("voices-file-id", V::FileId, "N", "The voice table's file id.", "198300"),
                     f("around", V::Number, "N", "Also the N text ids either side of each captured one.", "0")}));
    t.push_back(cmd("spoken-lines", kText, "Finds spoken lines by their words and who says them, as Pictures and sound > Spoken lines does.",
                    "gw2dat_cli spoken-lines --dat Gw2.dat --index gw2_index.db --words \"by the six\" --race human",
                    {dat(), f("words", V::Text, "TEXT", "Words of the line, in any order. Put \\\"quotes\\\" around an exact phrase."),
                     f("who", V::Text, "TEXT", "Words of the speaker's name, or \"voice 40\"."),
                     choice("race", "asura|charr|human|norn|sylvari|none", "Only voices of this race; none: the race is not told."),
                     choice("sex", "male|female", "Only male or only female voices."),
                     sw("plays", "Only lines with a sound that plays. It checks every sound, which takes up to half a minute."),
                     sw("text", "Only lines whose text reads."),
                     f("language", V::Text, "NAME", "The language of the text.", "English"),
                     f("limit", V::Number, "N", "How many lines to print.", "100"), f("offset", V::Number, "N", "How many to leave out first.", "0"),
                     index_db("The index database. With it the lines of the cutscenes are found too."),
                     f("keys", V::InFile, "<textkeys.csv>", "The captured string keys."),
                     f("textbase", V::InFile, "<strs_textbase.csv>", "The table `text-base` writes, for --keys.")}));
    t.push_back(writes(cmd("voice-export", kText, "One spoken line's audio, from its voice bank.",
                           "gw2dat_cli voice-export --dat Gw2.dat --voice-id 188189 --out line",
                           {dat(), req(f("voice-id", V::Id, "N", "The voice id.")),
                            req(f("out", V::OutFile, "<stem>", "The file to write, without its extension (the codec adds it).")),
                            f("index-file-id", V::FileId, "N", "The voice bank index's file id.", "184691"),
                            f("language", V::Number, "N", "The language number.", "0")})));
    t.push_back(writes(cmd("audio-extract", kText, "The audio of several entries, each as <out-dir>/<fileId>.<codec>.",
                           "gw2dat_cli audio-extract --dat Gw2.dat --file-ids 11571,11572 --out-dir audio",
                           {dat(), req(f("file-ids", V::Text, "A,B", "The file ids.")),
                            req(f("out-dir", V::OutDir, "<dir>", "The folder to write into."))})));
    t.push_back(cmd("music-list", kText, "Every music playlist of the global audio settings: name, category, files and timing.",
                    "gw2dat_cli music-list --dat Gw2.dat --template gw2_packfile.json --contains boss",
                    with_entry({dat(), tpl()}, {f("contains", V::Text, "a,b", "Only playlists whose name or category holds one of these (lower case).")},
                               false)));
    t.push_back(cmd("soundscan", kText, "Finds sound scripts by the names they hold.",
                    "gw2dat_cli soundscan --dat Gw2.dat --template gw2_packfile.json --contains waypoint",
                    {dat(), tpl(), f("contains", V::Text, "a,b", "The names to look for. Needed unless --dump is given."),
                     sw("dump", "Print every sound script whole, one JSON line each (a research aid)."), index_db()}));
    t.push_back(cmd("amsp-token", kText, "Which sound scripts name a token (a music playlist, a handler): one line per hit.",
                    "gw2dat_cli amsp-token --dat Gw2.dat --tokens bossmusic",
                    {dat(), req(f("tokens", V::Text, "a,b", "The token names (lower case).")),
                     f("min-size", V::Number, "N", "Also list every sound script of at least N bytes.", "0"), index_db()}));
    t.push_back(cmd("sound-code", kText, "What the handlers of a sound script do, which sounds they start, and the sounds a skin has of its own.",
                    "gw2dat_cli sound-code --dat Gw2.dat --template gw2_packfile.json --file-id 13211 --handler hwalkheel --set terraintype=grs",
                    {dat(), tpl(), f("file-id", V::FileId, "N", "The sound script. Needed unless --check or --skin is given."),
                     f("skin", V::Text, "N|all", "The sounds this skin has of its own when the weapon is drawn and put away. all: how many skins have some."),
                     sw("json", "With --skin: print JSON."),
                     f("cmap", V::InFile, "<content_map.bin>", "With --skin: the content map to use.", "beside the program"),
                     f("handler", V::Text, "a,b", "Only these handlers."),
                     f("set", V::Text, "name=value,...", "The values to run them with, such as terraintype=snd,foottype=hd."),
                     sw("raw", "Print the instructions instead of plain lines."),
                     sw("check", "Read every sound script of the index and count the handlers that decode."), index_db()}));
    t.push_back(cmd("map-sounds", kText, "Which sound scripts the content packs bind to a map's props, and the weather sounds.",
                    "gw2dat_cli map-sounds --dat Gw2.dat --template gw2_packfile.json --file-id 187611",
                    {dat(), tpl(), f("file-id", V::FileId, "N", "The map file. Without it: every prop sound script of the archive."),
                     index_db()}));
    t.push_back(cmd("cinematic-tracks", kText, "A cinematic's timeline: its tracks, their keys and the resources they name.",
                    "gw2dat_cli cinematic-tracks --dat Gw2.dat --file-id 47718",
                    with_entry({dat(), sw("details", "Include properties, channel labels and trigger payloads.")})));
}

// ------------------------------------------------------------------ effects --

void effects(std::vector<Command>& t) {
    t.push_back(cmd("fx-sim", kEffects, "Runs the reference particle simulation on one model's effects and prints its statistics.",
                    "gw2dat_cli fx-sim --dat Gw2.dat --file-id 1450958 --seconds 4 --frames 1",
                    {dat(), req(file_id("The model's file id.")), tpl_opt(),
                     f("seconds", V::Number, "S", "How long to simulate.", "4"),
                     f("dt", V::Number, "S", "The time step.", "1/60"),
                     f("seed", V::Number, "N", "The random seed.", "1"),
                     f("frames", V::Number, "K", "Print the particles of the last K steps.", "0"),
                     sw("rest-pose", "Emitters on bones the model's zeropose clip hides spawn nothing, as in the previews.")}));
    t.push_back(notes(
        cmd("fx-census", kEffects, "Which particle features the archive's models use, with example file ids; or every effect object by kind.",
            "gw2dat_cli fx-census --dat Gw2.dat --template gw2_packfile.json --count 2000",
            {dat(), index_db(), tpl_opt(),
             f("what", V::Text, "effects", "effects: every type-183 effect object by kind, instead of the models.", "the models"),
             f("offset", V::Number, "N", "Models: the first model of the slice.", "0"),
             f("count", V::Number, "N", "Models: how many models.", "all of them"),
             f("examples", V::Number, "N", "Models: example file ids kept per feature.", "8"),
             sw("emitters", "Models: also count per emitter (joints turned or scaled, spawn flags and shapes, size rates, flipbooks, shader inputs). Slower."),
             f("max-offset", V::Number, "N", "Effects: the last field offset compared.", "256")}),
        "Every model takes about 70 minutes; --what effects about a minute."));
    t.push_back(cmd("effscan", kEffects, "Scans a range of entries for models that carry particle clouds or effect lights.",
                    "gw2dat_cli effscan --dat Gw2.dat --template gw2_packfile.json --offset 400000 --count 5000",
                    {dat(), tpl(), f("offset", V::Number, "N", "The first MFT row.", "0"), f("count", V::Number, "N", "How many rows.", "20000"),
                     f("step", V::Number, "N", "Take every Nth row.", "1"), f("limit", V::Number, "N", "Stop after this many hits.", "40"),
                     f("min-size", V::Number, "N", "Skip entries smaller than N bytes.", "2000")}));
    const auto skillfx = [](bool exporting) {
        std::vector<Flag> v = {
            one(2, dat_opt("The archive.")),
            one(2, f("packs-dir", V::InDir, "<dir>", "Instead of --dat and --index: content packs as cntc-dump writes them. Offline.")),
            one(1, req(f("seed", V::Text, "A,B", "Skill ids of the set to export."))),
            one(1, req(f("profession", V::Text, "NAME", "Instead of --seed: every specialization of a profession (reads the GW2 API)."))),
            index_db(), tpl_opt(),
            f("logs", V::InDir, "<dir>", "ArcDPS logs (.evtc, .zevtc) to pair skills with effects from."),
            f("ei", V::InFile, "<EffectGUIDs.cs>", "Elite Insights' effect names, added to the effects."),
            f("elite", V::Id, "N", "The elite specialization whose players' pairings count.", "62"),
        };
        if (exporting) {
            v.insert(v.begin() + 4, req(f("out", V::OutDir, "<dir>", "The folder to write into.")));
            v.push_back(choice("pairings", "off|validate|apply", "off: the archive's own links only. validate: also a report of how the logs agree. apply: merge the pairings.",
                               "off; apply when --logs or --pairings-file is given"));
            v.push_back(f("pairings-file", V::InFile, "<json>", "A stored, reviewed pairing table (evtc-pairs writes one), instead of --logs."));
            v.push_back(f("report", V::OutFile, "<json>", "Where --pairings validate writes its report.", "<out>/pairings_report.json"));
            v.push_back(f("extra-asset", V::Text, "SKILL:MODEL,...", "A model the content graph does not reach from its skill, added by hand."));
            v.push_back(keep_far_copies());
            v.push_back(sw("fbx", "Also turn every .glb into an .fbx with Blender."));
            v.push_back(f("blender", V::InFile, "<blender.exe>", "The Blender for --fbx.", "the Blender found on this machine"));
            v.push_back(sw("dry-run", "Print how the pairings resolve (mode, source, table counts) and stop before the archive loads."));
        } else {
            v.push_back(f("out", V::OutFile, "<json>", "Write the table here (UTF-8).", "the table is printed"));
        }
        return v;
    };
    t.push_back(online(writes(notes(
        cmd("skillfx-export", kEffects, "A skill set's skills with their effect models, for the CastlemistSkillFx Unity importer.",
            "gw2dat_cli skillfx-export --dat Gw2.dat --seed 44364,41714 --out C:\\cm\\fb", skillfx(true)),
        "--profession goes online. Give --dat (with an index) or --packs-dir, and --seed or --profession."))));
    t.push_back(writes(notes(
        cmd("evtc-pairs", kEffects, "The skill-to-effect pairings ArcDPS logs give, with each effect's codename and model, as a table.",
            "gw2dat_cli evtc-pairs --dat Gw2.dat --seed 44364,41714 --logs logs --out fb_pairs.json", skillfx(false)),
        "The table is what skillfx-export --pairings-file reads.")));
}

// ------------------------------------------------------------------- census --

void census(std::vector<Command>& t) {
    const auto range = [](const char* count_default) {
        return std::vector<Flag>{f("offset", V::Number, "N", "The first MFT row.", "0"),
                                 f("count", V::Number, "N", "How many rows.", count_default)};
    };
    {
        std::vector<Flag> v = {dat(), f("container", V::Text, "FOURCC", "Only packfiles of this container (GRMT, MODL...).", "every packfile")};
        for (Flag x : range("20000")) v.push_back(x);
        v.push_back(f("step", V::Number, "N", "Take every Nth row.", "1"));
        v.push_back(f("limit", V::Number, "N", "Stop after this many hits.", "10"));
        v.push_back(f("min-size", V::Number, "N", "Skip entries smaller than N bytes.", "0"));
        t.push_back(cmd("scanpf", kCensus, "Scans a range of entries for packfiles of one container, and says which hold shader bytecode.",
                        "gw2dat_cli scanpf --dat Gw2.dat --container AMAT --count 50000", std::move(v)));
    }
    t.push_back(cmd("scancloth", kCensus, "Finds models that carry authored, simulated cloth.",
                    "gw2dat_cli scancloth --dat Gw2.dat --template gw2_packfile.json --ids rows.txt",
                    {dat(), tpl(), req(f("ids", V::InFile, "<file>", "The MFT rows to scan, one per line.")),
                     f("limit", V::Number, "N", "Stop after this many hits.", "20")}));
    {
        std::vector<Flag> v = {dat(), tpl(), f("ids", V::InFile, "<file>", "The MFT rows to scan, one per line.", "the --offset / --count range")};
        for (Flag x : range("20000")) v.push_back(x);
        v.push_back(f("step", V::Number, "N", "Take every Nth row.", "1"));
        v.push_back(f("limit", V::Number, "N", "The most importing models listed.", "20"));
        v.push_back(sw("uv-census", "Add the clips' UV animations by type, and how often a model's clips disagree on a rest value."));
        t.push_back(cmd("scananim", kCensus, "How models and animations are wired: animation-only files, models that import banks, models with clips of their own.",
                        "gw2dat_cli scananim --dat Gw2.dat --template gw2_packfile.json --count 50000", std::move(v)));
    }
    {
        std::vector<Flag> v = {dat(), tpl()};
        for (Flag x : range("20000")) v.push_back(x);
        v.push_back(f("step", V::Number, "N", "Take every Nth row.", "1"));
        v.push_back(f("models", V::Number, "N", "Stop after this many models.", "400"));
        t.push_back(cmd("matcensus", kCensus, "How material effect selection resolves across real models: the token rule against the fallback.",
                        "gw2dat_cli matcensus --dat Gw2.dat --template gw2_packfile.json --count 100000 --step 50", std::move(v)));
    }
    {
        std::vector<Flag> v = {dat(), tpl()};
        for (Flag x : range("every row")) v.push_back(x);
        v.push_back(f("out-dir", V::OutDir, "<dir>", "Write each distinct shader blob here once, as <hash>.bgfxsh."));
        t.push_back(writes(cmd("amat-census", kCensus, "Every shader file (AMAT) in a range: a hash of its opaque and transparent pixel shaders, one line each.",
                               "gw2dat_cli amat-census --dat Gw2.dat --template gw2_packfile.json --out-dir shaders", std::move(v))));
    }
    t.push_back(writes(cmd("amat-recipe-audit", kCensus, "Every shader file of the hand table: its derived profile against its row, one line each.",
                           "gw2dat_cli amat-recipe-audit --dat Gw2.dat --template gw2_packfile.json --out audit.jsonl",
                           {dat(), tpl(), f("out", V::OutFile, "<jsonl>", "Write the lines here.", "the lines are printed")})));
    t.push_back(writes(cmd("amat-hashes", kCensus, "For each listed shader file: its default recipe's pixel shader hashes, one line each.",
                           "gw2dat_cli amat-hashes --dat Gw2.dat --template gw2_packfile.json --ids-file amats.txt --out hashes.jsonl",
                           {dat(), tpl(), req(f("ids-file", V::InFile, "<file>", "The AMAT file ids, separated by spaces, commas or lines.")),
                            f("out", V::OutFile, "<jsonl>", "Write the lines here.", "the lines are printed")})));
    t.push_back(writes(cmd("profile-audit", kCensus, "The materials of an existing world export, each re-read from the archive with its game shaders.",
                           "gw2dat_cli profile-audit --dat Gw2.dat --template gw2_packfile.json --map-dir C:\\cm\\sv --out audit.jsonl",
                           {dat(), tpl(), req(f("map-dir", V::InDir, "<dir>", "The world export to audit (read only).")),
                            f("out", V::OutFile, "<jsonl>", "Write the lines here.", "the lines are printed"),
                            f("threads", V::Number, "N", "How many models are read at once.", "one per processor")})));
    t.push_back(cmd("sniff-census", kCensus, "Checks sniff against the browser: every entry's type, category and extension from its bytes, beside what the index says.",
                    "gw2dat_cli sniff-census --dat Gw2.dat --index gw2_index.db --stride 20",
                    {dat(), index_db(), tpl_opt(),
                     f("stride", V::Number, "N", "Read every Nth texture and packfile. Every other type is always read.", "1, all of them"),
                     f("offset", V::Number, "N", "The first entry of the slice.", "0"),
                     f("count", V::Number, "N", "How many entries.", "all of them"),
                     f("examples", V::Number, "N", "Base ids kept per difference.", "5"),
                     f("jobs", V::Number, "N", "Worker threads.", "4")}));
    t.push_back(cmd("fvf-census", kCensus, "Every model vertex buffer's format: bit counts, the buffers that set bits 24-31, and whether each length fits its stride.",
                    "gw2dat_cli fvf-census --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("offset", V::Number, "N", "The first model of the slice.", "0"),
                     f("count", V::Number, "N", "How many models.", "all of them"),
                     f("examples", V::Number, "N", "Examples kept per format.", "4")}));
    t.push_back(cmd("morph-census", kCensus, "Every model with blend shapes, with their names and sizes, and every animation that moves blend shapes, with how far each weight goes.",
                    "gw2dat_cli morph-census --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("offset", V::Number, "N", "The first model of the slice.", "0"),
                     f("count", V::Number, "N", "How many models.", "all of them")}));
    t.push_back(cmd("cloth-census", kCensus, "Every cloth piece's own bone weights: how many pieces have them, how many bones a vertex names, and whether the bones are in the skeleton.",
                    "gw2dat_cli cloth-census --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("offset", V::Number, "N", "The first model of the slice.", "0"),
                     f("count", V::Number, "N", "How many models.", "all of them"),
                     f("examples", V::Number, "N", "Examples kept per finding.", "6"),
                     choice("rows", "0|1", "1 also lists every model with cloth.", "0"),
                     choice("parts", "0|1", "1 lists instead, for every cloth piece, what the model's fixed meshes have in its place.", "0"),
                     f("bases-file", V::InFile, "<txt>", "Scan only these base ids (one per line).", "every model in the index")}));
    t.push_back(cmd("humanoid-census", kCensus, "Every model's skeleton as a Unity humanoid or not, grouped by rig; or one model's bone map.",
                    "gw2dat_cli humanoid-census --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("file-id", V::FileId, "N", "One model: print its verdict and bone map.", "the census"),
                     f("offset", V::Number, "N", "The first model of the slice.", "0"),
                     f("count", V::Number, "N", "How many models.", "all of them"),
                     f("step", V::Number, "N", "Read every Nth model.", "1"),
                     f("examples", V::Number, "N", "Example file ids kept per rig.", "6"),
                     sw("all", "List every rig, not only the humanoid and doubtful ones.")}));
    t.push_back(cmd("clip-census", kCensus, "Every rig with many animations, and which of them the basic choice of a model export keeps.",
                    "gw2dat_cli clip-census --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("min", V::Number, "N", "Only rigs with more animations than this.", "60"),
                     f("offset", V::Number, "N", "The first model of the slice.", "0"),
                     f("count", V::Number, "N", "How many models.", "all of them"),
                     f("step", V::Number, "N", "Read every Nth model.", "1"),
                     f("examples", V::Number, "N", "Example file ids kept per rig.", "6"),
                     sw("names", "Also list the animations, and the ones kept.")}));
    t.push_back(cmd("terrain-census", kCensus, "Every map's highest terrain height and its samples at exactly one value, against the cut hole tiles.",
                    "gw2dat_cli terrain-census --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("value", V::Number, "V", "The height counted.", "10000")}));
    t.push_back(cmd("map-overrides", kCensus, "Everything the maps change on the objects they place (textures, constants, permutation, colour, zones, decals), counted over all maps.",
                    "gw2dat_cli map-overrides --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("examples", V::Number, "N", "Maps and models listed per kind.", "12"),
                     f("map", V::Number, "FILEID", "One map only.", "all of them")}));
    t.push_back(cmd("map-layers", kCensus, "The texture layers of every material on the objects the maps place, by shader, with how much surface they cover.",
                    "gw2dat_cli map-layers --dat Gw2.dat --index gw2_index.db --template gw2_packfile.json",
                    {dat(), index_db(), tpl_opt(), f("map", V::Number, "FILEID", "One map only.", "all of them")}));
    t.push_back(cmd("audio-bank-census", kCensus, "Every audio bank walked by its structure, beside the old frame scan: slot states, codecs and proofs that each span decodes.",
                    "gw2dat_cli audio-bank-census --dat Gw2.dat --index gw2_index.db --limit 200",
                    {dat(), index_db(), f("limit", V::Number, "N", "The most banks walked.", "all of them"),
                     f("examples", V::Number, "K", "Example banks kept.", "8"),
                     choice("decode", "0|1", "0 skips decoding each span.", "1"),
                     f("voices-file-id", V::FileId, "N", "The voice table's file id.", "198300"),
                     choice("asnd", "0|1", "1 also compares every standalone sound.", "0"),
                     choice("banks", "0|1", "0 skips the banks (the standalone sounds only).", "1")}));
    t.push_back(writes(cmd("cntc-dump", kCensus, "Every content pack, decompressed, with a manifest of their base ids, file ids and sizes.",
                           "gw2dat_cli cntc-dump --dat Gw2.dat --out-dir packs",
                           {dat(), req(f("out-dir", V::OutDir, "<dir>", "The folder to write into.")), index_db()})));
}

// -------------------------------------------------------------------- index --

void index(std::vector<Command>& t) {
    {
        Command c;
        c.program = "gw2index";
        c.name = "";
        c.group = kIndex;
        c.summary = "Builds the index database from a Gw2.dat: every entry's ids, sizes, type and chunks. A second run reads only what changed.";
        c.example = "gw2index --dat Gw2.dat --out gw2_index.db --template gw2_packfile.json";
        c.flags = {req(f("dat", V::Dat, "<Gw2.dat>", "The archive to index.")),
                   req(f("out", V::OutFile, "<gw2_index.db>", "The index to build or update. It is replaced only once the new one is complete.")),
                   f("template", V::Template, "<gw2_packfile.json>", "The struct template: adds struct variants and the clue tables the name guesses read.",
                     "an index without them"),
                   f("threads", V::Number, "N", "How many entries are read at once.", "one per processor"),
                   sw("full", "Read every entry again, instead of skipping the unchanged ones."),
                   sw("replace-damaged", "Allow replacing an --out that SQLite reports as corrupt (never a file that is no database).")};
        c.writes = true;
        c.notes = "Exit codes: 0 published, 1 failed, 2 usage, 3 complete but the index is in use (close it and run again), "
                  "4 cancelled (run again to resume), 5 replaced but not read back.";
        t.push_back(c);
    }
    const Flag history = f("history", V::InFile, "<history.db>", "The observation history database.");
    t.push_back(writes(positional(
        cmd("history record", kIndex, "Records a complete index generation in the observation history, at the current time.",
            "gw2dat_cli history record --history observations.db --index gw2_index.db",
            {req(f("index", V::IndexDb, "<gw2_index.db>", "The complete index to record.")),
             f("history", V::OutFile, "<history.db>", "The history database to add to.", "<index>.history.db"),
             f("cmap", V::InFile, "<content_map.bin>", "The content map of the same game version: records the items and skins too.")}),
        "")));
    t.push_back(cmd("history list", kIndex, "The revisions the observation history holds.",
                    "gw2dat_cli history list --history observations.db", {req(history)}));
    t.push_back(cmd("history events", kIndex, "What changed between recorded revisions: additions, removals, retargets, payload changes and relocations.",
                    "gw2dat_cli history events --history observations.db --since 0",
                    {req(history), f("since", V::Number, "N", "Only events after revision N (0-based); -1 for all.", "all events")}));
    t.push_back(writes(cmd("history backfill", kIndex, "Imports an older saved index into the observation history, oldest first.",
                           "gw2dat_cli history backfill --history observations.db --index older.db --observed-at 2026-12-06T00:33:41Z",
                           {req(f("history", V::OutFile, "<history.db>", "The history database to add to.")),
                            req(f("index", V::IndexDb, "<older.db>", "The older complete index.")),
                            f("observed-at", V::Text, "YYYY-MM-DDTHH:MM:SSZ", "When that index was observed, in UTC.",
                              "the index file's modification time"),
                            f("cmap", V::InFile, "<content_map.bin>", "The content map of the same game version: records the items and skins too.")})));
    t.push_back(writes(cmd("whats-new", kIndex, "What a game update brought: new, changed and gone skins, items, models, textures, maps, sounds and texts.",
                           "gw2dat_cli whats-new --out whats-new.json",
                           {f("index", V::IndexDb, "<gw2_index.db>", "The index whose history to read (<index>.history.db).", "dumps\\index\\gw2_index.db"),
                            f("history", V::InFile, "<history.db>", "The history database itself, in place of --index."),
                            f("update", V::Number, "N", "Which update: a number from the \"updates\" list.", "the newest"),
                            f("change", V::Text, "new|changed|gone", "Only these entries.", "all"),
                            f("category", V::Text, "NAME", "Only Skins, Items, Models, Textures, Maps, Sounds, Text or Other.", "all"),
                            f("cmap", V::InFile, "<content_map.bin>", "The content map to name files from. It must be of that update.", "content_map.bin beside the program"),
                            f("out", V::OutFile, "<whats-new.json>", "The file to write the list to.", "the list is printed")})));
    t.push_back(writes(cmd("gen-template", kIndex, "Generates the struct template (gw2_packfile.json) from the game's executable.",
                           "gw2dat_cli gen-template --exe Gw2-64.exe --out gw2_packfile.json",
                           {req(f("exe", V::InFile, "<Gw2-64.exe>", "The game's executable.")),
                            req(f("out", V::OutFile, "<gw2_packfile.json>", "The template to write."))})));
}

// ---------------------------------------------------------------------- app --

void app(std::vector<Command>& t) {
    Command c;
    c.program = "castlemist";
    c.name = "";
    c.group = kApp;
    c.summary = "The application. Opens the browser shell, optionally on an archive and one of its entries.";
    c.example = "castlemist \"C:\\Program Files\\Guild Wars 2\\Gw2.dat\" 477426";
    c.positional = "[Gw2.dat] [baseId]";
    c.flags = {sw("classic", "Open the classic window this once, instead of the browser shell.")};
    c.notes = "The first argument, when it is a file that exists, is the archive to open; the second is the base id to show. "
              "CASTLEMIST_SHELL=classic and Help > Use the classic window next time open the classic window too. "
              "Started from here it would open a second window, so it is listed, not run.";
    t.push_back(c);
}

} // namespace

std::vector<Command> build_commands() {
    std::vector<Command> t;
    inspect(t);
    extract(t);
    models(t);
    maps(t);
    npc(t);
    text(t);
    effects(t);
    census(t);
    index(t);
    app(t);
    return t;
}

std::vector<const char*> build_groups() {
    return {kInspect, kExtract, kModels, kMaps, kNpc, kText, kEffects, kCensus, kIndex, kApp};
}

} // namespace castlemist::cli::detail
