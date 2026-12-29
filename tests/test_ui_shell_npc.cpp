/// @file
/// @brief The NPC window's names, search, uses and voice lines on made-up data
///        (castlemist/ui/shell_npc_facts.h, shell_npc_words.h, shell_npc_find.h, shell_npc.h).
///        No game data and no sound.

#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_npc_facts.h"
#include "castlemist/ui/shell_npc_find.h"
#include "castlemist/ui/shell_npc_words.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace npc = castlemist::npc;
namespace cntc = castlemist::cntc;
namespace extract = castlemist::extract;

namespace {

using Ids = std::vector<uint32_t>;

/// A one-chunk packfile with 64-bit pointers, built front to back.
struct Pf {
    std::vector<uint8_t> b;
    size_t chunk = 0;
    Pf(const char* container, const char* chunk_name) {
        b = {'P', 'F', 5, 0, 0, 0, 12, 0};
        b.insert(b.end(), container, container + 4);
        chunk = b.size();
        b.insert(b.end(), chunk_name, chunk_name + 4);
        for (uint32_t v : {0u, 16u << 16, 0u}) u32(v);
    }
    void u32(uint32_t v) {
        for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k)));
    }
    /// {u32 count; i64 pointer}; the pointer is set by point().
    size_t array_ptr(size_t count) {
        u32(uint32_t(count));
        b.insert(b.end(), 8, 0);
        return b.size() - 8;
    }
    void point(size_t at) {   // the pointer at @p at points at what comes next
        const uint64_t rel = b.size() - at;
        for (int k = 0; k < 8; ++k) b[at + size_t(k)] = uint8_t(rel >> (8 * k));
    }
    std::vector<uint8_t> finish() {
        const uint32_t size = uint32_t(b.size() - chunk - 8);
        for (int k = 0; k < 4; ++k) b[chunk + 4 + size_t(k)] = uint8_t(size >> (8 * k));
        return b;
    }
};

std::vector<uint8_t> voice_table(const std::vector<std::pair<uint32_t, uint32_t>>& rows) {
    Pf p("txtv", "txtv");
    p.point(p.array_ptr(rows.size()));
    for (const auto& [text, voice] : rows) {
        p.u32(text);
        p.u32(voice);
    }
    return p.finish();
}

std::vector<uint8_t> variant_table(const std::vector<std::pair<uint32_t, Ids>>& rows) {
    Pf p("txtV", "vari");
    p.point(p.array_ptr(rows.size()));
    std::vector<size_t> at;
    for (const auto& [text, voices] : rows) {
        p.u32(text);
        at.push_back(p.array_ptr(voices.size()));
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        p.point(at[i]);
        for (uint32_t v : rows[i].second) p.u32(v);
    }
    return p.finish();
}

/// A content pack of creatures and line groups.
struct Content {
    cntc::Pack pack;
    uint32_t add(uint32_t type, uint32_t size) {
        cntc::Object o;
        o.type = type;
        o.begin = uint32_t(pack.content.size());
        pack.content.resize(pack.content.size() + size, 0);
        o.end = uint32_t(pack.content.size());
        pack.objects.push_back(o);
        return o.begin;
    }
    void put(uint32_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) pack.content[at + size_t(k)] = uint8_t(v >> (8 * k));
    }
    void ref(uint32_t at, uint32_t target) {
        for (auto& o : pack.objects)
            if (at >= o.begin && at < o.end) o.refs.push_back({at - o.begin, 0, target, false});
        put(at, target);
    }
    uint32_t group(uint32_t id, const Ids& texts) {
        const uint32_t g = add(140, 80);
        put(g + 20, id);
        put(g + 48, uint32_t(texts.size()));
        ref(g + 40, g + 80);
        for (uint32_t t : texts) put(add(141, 24) + 16, t);
        return g;
    }
    uint32_t creature(uint64_t guid, uint32_t id, uint32_t name, uint32_t about = 0) {
        const uint32_t c = add(67, 416);
        put(c, uint32_t(guid));
        put(c + 4, uint32_t(guid >> 32));
        put(c + 40, id);
        put(c + 400, about);
        put(c + 404, name);
        return c;
    }
};

std::array<uint8_t, 16> guid_bytes(uint64_t v) {
    std::array<uint8_t, 16> g{};
    for (int k = 0; k < 8; ++k) g[size_t(k)] = uint8_t(v >> (8 * k));
    return g;
}

npc::NpcRecord record(uint32_t id, uint32_t model, const char* codename, const char* race = "") {
    npc::NpcRecord r;
    r.id = id;
    r.model = model;
    r.codename = codename;
    r.race = race;
    return r;
}

shell::NpcText reads(const wchar_t* text, uint32_t file = 0) {
    shell::NpcText t;
    t.found = true;
    t.text = text;
    t.file = file;
    return t;
}

shell::NpcText locked() {
    shell::NpcText t;
    t.found = t.locked = true;
    return t;
}

/// 10 Zebra (speaks 501 and the locked 502), 20 with a locked name (speaks 502, in scene 900),
/// 30 named online only, 40 an umlaut, 50 nothing.
npc::Catalogue catalogue() {
    npc::Catalogue c;
    c.npcs = {record(10, 100, "a1", "bear"), record(20, 100, "b2", "bear"), record(30, 200, "c3"), record(40, 200, "d4"), record(50, 0, "e5")};
    c.npcs[2].name = "Mini Moa";
    c.npcs[2].minipet = 7;
    c.npcs[0].skills = {77};
    return c;
}

shell::NpcFacts facts() {
    shell::NpcFacts f;
    f.npcs = {{10, 401, 0, {501, 502}, {}}, {20, 402, 412, {502}, {900}}, {40, 404, 0, {}, {}}};
    return f;
}

shell::NpcWords words() {
    shell::NpcWords w;
    w.texts[401] = reads(L"Zebra", 700);
    w.texts[402] = locked();
    w.texts[404] = reads(L"\u00C4lteste");
    w.texts[412] = reads(L"Keeps the old gate.");
    w.texts[501] = reads(L"Stay\nclose to me!");
    w.texts[502] = locked();
    w.scenes[900] = {{900, 8001, 0, L"The dragon wakes"}, {900, 8002, 503, L""}};
    return w;
}

shell::NpcFinder::Source source() {
    shell::NpcFinder::Source s;
    s.catalogue = std::make_shared<npc::Catalogue>(catalogue());
    s.facts = std::make_shared<shell::NpcFacts>(facts());
    s.words = std::make_shared<shell::NpcWords>(words());
    return s;
}

Ids found(const shell::NpcFinder& f, const std::string& query, bool named_only = false) {
    Ids ids;
    for (uint32_t row : f.find(query, named_only)) ids.push_back(f.rows()[row].npc->id);
    return ids;
}

} // namespace

// ---- the facts ---------------------------------------------------------------------------

CM_TEST(ui_shell_npc, the_facts_hold_names_lines_and_scenes) {
    Content c;
    const uint32_t speaker = c.creature(0x1111, 10, 401, 411);
    const uint32_t other = c.creature(0x2222, 20, 0);
    c.creature(0x3333, 30, 0);   // nothing to tell: left out
    const uint32_t g = c.group(5, {502, 501});
    c.ref(speaker + 60, g);
    c.ref(other + 60, g);   // two creatures can say one line
    shell::NpcFactScan scan;
    scan.add_pack(0, c.pack);
    extract::CinematicView scene;
    scene.species.resize(3);
    scene.species[0].id = guid_bytes(0x1111);
    scene.species[1].id = guid_bytes(0x9999);   // nobody's
    scan.add_scene(900, scene);
    scan.add_scene(900, scene);
    const shell::NpcFacts f = scan.finish();
    CHECK(!f.names_moved);
    CHECK_EQ(f.npcs.size(), size_t(2));
    CHECK(f.find(10) && *f.find(10) == shell::NpcFact(10, 401, 411, {501, 502}, {900}));
    CHECK(f.find(20) && *f.find(20) == shell::NpcFact(20, 0, 0, {501, 502}, {}));
    CHECK(!f.find(30));
}

// The known creatures prove where the name stands. When one holds another number there, a
// game patch moved the field, and no number is taken for a name.
CM_TEST(ui_shell_npc, a_moved_name_field_gives_no_names) {
    for (const bool moved : {false, true}) {
        Content c;
        uint32_t id = 0;
        for (const auto& a : castlemist::cmap::text_name_anchors())
            if (a.type == 67) {
                c.creature(a.guid, a.id, a.text + (moved ? 1 : 0));
                id = a.id;
            }
        CHECK(id != 0);
        const uint32_t speaker = c.creature(0x1111, 999999, 401);
        c.ref(speaker + 60, c.group(5, {501}));
        shell::NpcFactScan scan;
        scan.add_pack(0, c.pack);
        const shell::NpcFacts f = scan.finish();
        CHECK_EQ(f.names_moved, moved);
        CHECK_EQ(f.find(id) != nullptr, !moved);
        CHECK(f.find(999999) && f.find(999999)->name_text == (moved ? 0u : 401u));
        CHECK_EQ(f.find(999999)->lines.size(), size_t(1));   // the lines stand all the same
    }
}

CM_TEST(ui_shell_npc, the_facts_come_back_from_their_file_and_a_damaged_one_does_not) {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("cm-npc-facts-" + std::to_string(GetCurrentProcessId()));
    shell::NpcFacts f = facts();
    f.revision = "today";
    f.unread = 3;
    CHECK(shell::save_npc_facts(f, file));
    const auto back = shell::load_npc_facts(file, "today");
    CHECK(back && back->npcs == f.npcs && back->unread == 3 && !back->names_moved);
    CHECK(!shell::load_npc_facts(file, "after a patch"));
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    for (size_t n = 0; n < bytes.size(); n += 3) {
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(bytes.data(), std::streamsize(n));
        CHECK(!shell::load_npc_facts(file, "today"));
    }
    std::filesystem::remove(file);
    CHECK(!shell::load_npc_facts(file, "today"));
}

// ---- voices and scenes -------------------------------------------------------------------

CM_TEST(ui_shell_npc, a_text_finds_its_voices_in_both_tables) {
    const shell::NpcVoices v(voice_table({{501, 9001}, {501, 9001}, {502, 9002}, {503, 0}}), variant_table({{504, {9010, 9011, 9010}}, {505, {}}}));
    CHECK(v.of(501) == Ids{9001});
    CHECK(v.of(503).empty());
    CHECK((v.of(504) == Ids{9010, 9011}));   // said differently to different heroes, each once
    CHECK(v.of(999).empty());
    CHECK_EQ(v.text_of(9011), uint32_t(504));
    CHECK_EQ(v.text_of(1), uint32_t(0));
    const shell::NpcVoices broken({1, 2, 3}, voice_table({{501, 9001}}));   // neither is the table it should be
    CHECK(broken.of(501).empty());
}

CM_TEST(ui_shell_npc, a_scenes_lines_are_in_the_language_asked_for) {
    extract::CinematicView scene;
    scene.text.resize(5);
    scene.text[0].voiceId = 1;
    scene.text[0].entries = {{0, L"Hello"}, {2, L"Bonjour"}};
    scene.text[1].entries = {{3, L"Nur Deutsch"}};
    scene.text[2] = scene.text[0];       // again
    scene.text[3].voiceId = 4;           // a sound without words
    const auto french = shell::npc_scene_lines(scene, 900, 2);   // the fifth has nothing
    CHECK_EQ(french.size(), size_t(3));
    CHECK(french[0].text == L"Bonjour" && french[0].voice == 1 && french[0].scene == 900);
    CHECK(french[1].text == L"Nur Deutsch");
    CHECK(french[2].text.empty() && french[2].voice == 4);
    CHECK(shell::npc_scene_lines(scene, 900, 4)[0].text == L"Hello");   // none in Spanish: English

    scene.text.assign(2000, {});
    for (uint32_t i = 0; i < scene.text.size(); ++i) scene.text[i].voiceId = i + 1;
    CHECK_EQ(shell::npc_scene_lines(scene, 900, 0).size(), shell::kMaxNpcSceneLines);
}

// ---- names and search --------------------------------------------------------------------

CM_TEST(ui_shell_npc, names_come_from_the_game_and_a_locked_one_shows_its_number) {
    const shell::NpcFinder f(source());
    CHECK((found(f, "") == Ids{40, 30, 10, 20, 50}));   // by name, any alphabet; then the rest by number
    CHECK_EQ(f.named(), size_t(3));
    CHECK_EQ(f.locked(), size_t(1));
    const auto& r = f.rows();
    CHECK_EQ(r[2].name, std::string("Zebra"));
    CHECK(r[1].named == shell::NpcNamed::Online && r[2].named == shell::NpcNamed::Game);
    CHECK_EQ(r[3].name, std::string("Locked (text 402)"));
    CHECK(r[3].named == shell::NpcNamed::Locked && !r[3].has_name());
    CHECK(r[4].name.empty() && r[4].named == shell::NpcNamed::No);
    CHECK((found(f, "", true) == Ids{40, 30, 10}));

    // Before the words are read the names already here stand in.
    shell::NpcFinder::Source early = source();
    early.words = nullptr;
    early.game_name = [](uint32_t id) { return id == 20 ? std::string("Early") : std::string(); };
    CHECK((found(shell::NpcFinder(early), "", true) == Ids{20, 30}));
    CHECK(shell::NpcFinder(shell::NpcFinder::Source{}).find("x", false).empty());
}

CM_TEST(ui_shell_npc, one_search_takes_names_numbers_and_words) {
    shell::NpcFinder::Source s = source();
    s.skill_name = [](uint32_t id) { return id == 77 ? std::string("Fireball") : std::string(); };
    s.looks_like = [](uint32_t model) { return model == 200 ? std::string("moa bird") : std::string(); };
    s.files = [](uint32_t id) { return id == 40 ? Ids{123456} : Ids{}; };
    const shell::NpcFinder f(s);
    CHECK((found(f, "  zEB ") == Ids{10}));
    CHECK((found(f, "\xC3\xA4lt") == Ids{40}));        // a lower-case umlaut finds the capital one
    CHECK((found(f, "fireball") == Ids{10}));
    CHECK((found(f, "moa") == Ids{40, 30}));           // the model's words and the online name
    CHECK((found(f, "b2") == Ids{20}));                // a code name
    CHECK((found(f, "stay close") == Ids{10}));        // what it says, over the line break
    CHECK((found(f, "dragon") == Ids{20}));            // what is said in its scene
    CHECK((found(f, "old gate") == Ids{20}));          // its description
    CHECK(found(f, "locked").empty());                 // "Locked" is not a name
    CHECK((found(f, "dragon", true)).empty());         // and named only holds here too

    CHECK((found(f, "20") == Ids{20, 40, 30}));        // its own number first, then models with 20 in them
    CHECK((found(f, "502") == Ids{10, 20}));           // a text two NPCs say, locked or not
    CHECK((found(f, "900") == Ids{20}));               // a scene's file
    CHECK((found(f, "123456") == Ids{40}));            // a file of the NPC
    CHECK(found(f, "12345").empty());                  // part of a file number is not one
    CHECK(found(f, "99999999999999").empty());
    const std::string link = castlemist::chat::encode_id(3, 501);
    CHECK((found(f, link) == Ids{10}));
    CHECK(found(f, castlemist::chat::encode_id(2, 501)).empty());   // an item's link names no NPC
    CHECK(found(f, "[&broken").empty());

    CHECK(f.says(501, "CLOSE") && !f.says(501, "far") && !f.says(502, "e") && !f.says(501, ""));
    CHECK(f.named_by(2, "zebra") && !f.named_by(2, "close") && !f.named_by(99, "zebra"));
}

// ---- the window's state ------------------------------------------------------------------

CM_TEST(ui_shell_npc, the_picked_npc_shows_what_it_uses_and_says) {
    shell::NpcTool t(nullptr);
    unsigned seen = 0;
    t.on_change = [&](unsigned c) { seen |= c; };
    int sounds = 0;
    t.play_sound = [&](castlemist::snd::Pcm&&) { return ++sounds, false; };
    t.set_catalogue(catalogue());
    CHECK_EQ(t.npc_row(0).id, uint32_t(30));   // the one name known so far
    t.set_facts(facts(), shell::NpcVoices(voice_table({{501, 9001}}), {}), words(), {"English", "Deutsch"});
    CHECK(t.status().find("5 NPCs") == 0 && t.status().find("3 named") != std::string::npos &&
          t.status().find("1 with a locked name") != std::string::npos && t.status().find("2 with voice lines") != std::string::npos);
    CHECK_EQ(t.languages().size(), size_t(2));
    CHECK_EQ(t.npc_count(), size_t(5));
    CHECK_EQ(t.groups()[1].label, std::string("model 100 \xC2\xB7 has Zebra"));   // the other one there is not a Zebra
    CHECK_EQ(t.npc_row(2).name, std::string("Zebra"));
    CHECK_EQ(t.npc_row(2).lines, 2);
    CHECK(t.npc_row(2).named && !t.npc_row(3).named);
    CHECK_EQ(t.npc_row(99).id, uint32_t(0));

    const auto use = [&](const std::string& what) -> const shell::NpcTool::UseRow* {
        for (const auto& u : t.uses())
            if (u.what == what) return &u;
        return nullptr;
    };
    t.select_npc(2, true);
    CHECK((seen & shell::NpcTool::Uses) && (seen & shell::NpcTool::Lines));
    CHECK(use("Model") && use("Model")->file == 100);
    CHECK(use("Name") && use("Name")->file == 700 && use("Name")->note.find("Zebra") == 0);
    CHECK(use("Code name") && use("Code name")->note == "a1" && use("Code name")->file == 0);
    CHECK(use("Skill") != nullptr);
    CHECK_EQ(t.lines().size(), size_t(2));
    CHECK(t.lines()[0].open && t.lines()[0].text == "Stay close to me!" && t.lines()[0].voice == 9001);
    CHECK(!t.lines()[1].open && t.lines()[1].text == "Locked (text 502)" && t.lines()[1].voice == 0);
    t.play_line(1);   // it has no sound: the status says so, and nothing plays
    CHECK_EQ(t.status(), std::string(shell::pack_voice_reason(shell::PackVoice::None)));
    CHECK_EQ(t.line(), -1);
    t.play_line(99);
    t.open_use(99);
    CHECK_EQ(sounds, 0);

    t.select_npc(3, true);   // in a scene
    CHECK(use("Scene") && use("Scene")->file == 900);
    CHECK(use("Name") && use("Name")->note == "Locked (text 402)");
    CHECK(use("Description") && use("Description")->note.find("Keeps the old gate.") == 0);
    CHECK_EQ(t.lines().size(), size_t(3));
    CHECK(t.lines()[1].scene == 900 && t.lines()[1].text == "The dragon wakes");
    CHECK(t.lines()[2].scene == 900 && !t.lines()[2].open);

    t.select_npc(4, true);
    CHECK(t.lines().empty());
    CHECK_EQ(t.lines_note(), std::string("The game file links no voice line to this NPC"));
}

CM_TEST(ui_shell_npc, a_search_brings_the_line_it_found_to_the_top) {
    shell::NpcTool t(nullptr);
    t.set_catalogue(catalogue());
    t.set_facts(facts(), {}, words(), {"English"});
    t.set_filter("dragon");
    CHECK_EQ(t.npc_count(), size_t(1));
    CHECK_EQ(t.status(), std::string("1 of 5 NPCs found"));
    t.select_npc(0, true);
    CHECK(t.lines().size() == 3 && t.lines()[0].found && t.lines()[0].text == "The dragon wakes");
    CHECK(!t.lines()[1].found);
    CHECK(t.found_by_line());

    t.set_filter("bear");   // by its race: not by a line
    CHECK_EQ(t.npc_count(), size_t(2));
    CHECK(t.current() && t.current()->id == 20);
    CHECK(!t.found_by_line());

    t.set_filter("");
    t.set_filter("20");   // its own number picks it, wherever the list stood
    CHECK(t.current() && t.current()->id == 20);
    CHECK_EQ(t.npc(), 0);
    t.set_filter("");
    t.set_named_only(true);
    CHECK_EQ(t.npc_count(), size_t(3));
    t.set_filter("no such words");
    CHECK_EQ(t.npc_count(), size_t(0));
    CHECK(t.groups().empty() && !t.current());
    t.set_language(5);   // there is no such one
    CHECK_EQ(t.language(), 0);
}
