/// @file
/// @brief The TextPack browser (castlemist/ui/shell_textpack.h) on synthetic files:
///        rows, pages, search, go to id, speakers, and files that do not read.
///        No game data: the browser is opened without an archive.

#include "test_framework.h"

#include "castlemist/ui/shell_textpack.h"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace cntc = castlemist::cntc;

namespace {

/// A one-chunk packfile with 64-bit pointers, built front to back.
struct Pf {
    std::vector<uint8_t> b;
    size_t chunk = 0;
    Pf(const char* container, const char* chunk_name) {
        b = {'P', 'F', 5, 0, 0, 0, 12, 0};
        b.insert(b.end(), container, container + 4);
        chunk = b.size();
        b.insert(b.end(), chunk_name, chunk_name + 4);
        u32(0); u16(0); u16(16); u32(0);
    }
    void u16(uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
    void u32(uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }
    size_t zeros(size_t n) { const size_t at = b.size(); b.insert(b.end(), n, 0); return at; }
    size_t array_ptr(uint32_t count) { const size_t at = b.size(); u32(count); zeros(8); return at; }
    /// The pointer at @p at points at @p target.
    void ptr(size_t at, size_t target) {
        const int64_t rel = int64_t(target) - int64_t(at);
        for (int k = 0; k < 8; ++k) b[at + size_t(k)] = uint8_t(uint64_t(rel) >> (8 * k));
    }
    std::vector<uint8_t> finish() {
        const uint32_t size = uint32_t(b.size() - chunk - 8);
        for (int k = 0; k < 4; ++k) b[chunk + 4 + size_t(k)] = uint8_t(size >> (8 * k));
        return b;
    }
};

/// txtv: {array_ptr voices -> {u32 textId, u32 voiceId}}.
std::vector<uint8_t> txtv(const std::vector<std::pair<uint32_t, uint32_t>>& rows) {
    Pf p("txtv", "txtv");
    const size_t arr = p.array_ptr(uint32_t(rows.size()));
    p.ptr(arr + 4, p.b.size());
    for (const auto& [t, v] : rows) { p.u32(t); p.u32(v); }
    return p.finish();
}

/// txtV: {array_ptr records -> {u32 textId; array_ptr voiceIds}}.
std::vector<uint8_t> txtV(const std::vector<std::pair<uint32_t, std::vector<uint32_t>>>& rows) {
    Pf p("txtV", "vari");
    const size_t arr = p.array_ptr(uint32_t(rows.size()));
    p.ptr(arr + 4, p.b.size());
    std::vector<size_t> recs;
    for (const auto& r : rows) {
        p.u32(r.first);
        recs.push_back(p.array_ptr(uint32_t(r.second.size())));
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        p.ptr(recs[i] + 4, p.b.size());
        for (uint32_t v : rows[i].second) p.u32(v);
    }
    return p.finish();
}

/// txtm: {u32 perFile; array_ptr languages -> {array_ptr filenames -> ptr -> reference}};
/// 0 is a null filename.
std::vector<uint8_t> txtm(uint32_t per_file, const std::vector<std::vector<uint32_t>>& languages) {
    Pf p("txtm", "txtm");
    p.u32(per_file);
    const size_t larr = p.array_ptr(uint32_t(languages.size()));
    const size_t langs = p.zeros(12 * std::max<size_t>(languages.size(), 1));
    p.ptr(larr + 4, langs);
    for (size_t l = 0; l < languages.size(); ++l) {
        const auto& files = languages[l];
        for (int k = 0; k < 4; ++k) p.b[langs + 12 * l + size_t(k)] = uint8_t(files.size() >> (8 * k));
        if (files.empty()) continue;
        const size_t farr = p.zeros(8 * files.size());
        p.ptr(langs + 12 * l + 4, farr);
        for (size_t j = 0; j < files.size(); ++j) {
            if (!files[j]) continue;
            const uint16_t hi = uint16_t(0x100 + (files[j] - 1) / 0xFF00);
            const uint16_t lo = uint16_t(files[j] + 0xFF00FF - 0xFF00u * hi);
            p.ptr(farr + 8 * j, p.b.size());
            p.u16(lo); p.u16(hi); p.zeros(4);
        }
    }
    return p.finish();
}

bool never() { return false; }

/// A content pack built object by object.
struct Content {
    cntc::Pack pack;
    uint32_t add(uint32_t type, uint32_t size) {
        cntc::Object o;
        o.type = type;
        o.begin = uint32_t(pack.content.size());
        pack.content.resize(pack.content.size() + size, 0);
        o.end = uint32_t(pack.content.size());
        pack.objects.push_back(o);
        put(o.begin + 16, type);
        return o.begin;
    }
    void put(uint32_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) pack.content[at + size_t(k)] = uint8_t(v >> (8 * k));
    }
    /// A reference at @p at (absolute) to the object at @p target of this pack, or of
    /// pack @p file when @p external.
    void ref(uint32_t at, uint32_t target, bool external = false, uint32_t file = 0) {
        for (auto& o : pack.objects)
            if (at >= o.begin && at < o.end) {
                o.refs.push_back({at - o.begin, file, target, external});
                std::sort(o.refs.begin(), o.refs.end(), [](const auto& a, const auto& b) { return a.field < b.field; });
            }
        put(at, target);
    }
    /// A line group (type 140) with id @p id, its lines (type 141) for @p texts right after it.
    uint32_t group(uint32_t id, const std::vector<uint32_t>& texts) {
        const uint32_t g = add(140, 80);
        put(g + 20, id);
        put(g + 48, uint32_t(texts.size()));
        ref(g + 40, g + 80);
        for (uint32_t t : texts) put(add(141, 24) + 16, t);
        return g;
    }
    uint32_t creature(uint32_t id) {
        const uint32_t c = add(67, 64);
        put(c + 40, id);
        return c;
    }
    /// Line record @p i of the group at @p g (as group() lays them out).
    static uint32_t line(uint32_t g, uint32_t i) { return g + 80 + 24 * i; }
    /// A voice role (type 420): id +20, race +40, sex +44.
    uint32_t role(uint32_t id, uint32_t race, uint32_t sex) {
        const uint32_t r = add(420, 80);
        put(r + 20, id);
        put(r + 40, race);
        put(r + 44, sex);
        return r;
    }
    /// A script slot for the group at @p g: type 175 (the player's) or 176 (@p name
    /// is the textId of the speaker's name). @p lines are line records it says: each
    /// gets a pair in the data after the slot, the line and 24 bytes on the slot.
    uint32_t slot(uint32_t type, uint32_t g, uint32_t name, const std::vector<uint32_t>& lines) {
        const uint32_t head = type == 175 ? 48 : 80;
        const uint32_t s = add(type, head + 88 * uint32_t(lines.size()));
        ref(s + 40, g);
        if (type == 176) put(s + 72, name);
        for (uint32_t i = 0; i < lines.size(); ++i) {
            ref(s + head + 88 * i, lines[i]);
            ref(s + head + 88 * i + 24, s);
        }
        return s;
    }
};

} // namespace

CM_TEST(ui_shell_textpack, search_ignores_case_and_empty_matches_all) {
    CHECK(shell::pack_matches(L"Wildflame Caverns", L"caverns"));
    CHECK(shell::pack_matches(L"Wildflame Caverns", L""));
    CHECK_FALSE(shell::pack_matches(L"Wildflame Caverns", L"karma"));
    CHECK_FALSE(shell::pack_matches(L"", L"a"));
}

CM_TEST(ui_shell_textpack, the_summary_says_where_the_page_is) {
    shell::PackPage p;
    CHECK_EQ(shell::pack_summary(p), std::string("No lines"));
    p.searched = true;
    CHECK_EQ(shell::pack_summary(p), std::string("No lines match"));
    p.searched = false;
    p.total = p.all = 256169;
    p.start = 100;
    CHECK_EQ(shell::pack_summary(p), std::string("Lines 101 to 200 of 256,169"));
    p.start = 256100;
    CHECK_EQ(shell::pack_summary(p), std::string("Lines 256,101 to 256,169 of 256,169"));
    p.searched = true;
    p.total = 3;
    p.start = 0;
    CHECK_EQ(shell::pack_summary(p), std::string("Lines 1 to 3 of 3 that match (256,169 in all)"));
}

CM_TEST(ui_shell_textpack, every_voice_state_has_a_word_and_only_play_has_no_reason) {
    using V = shell::PackVoice;
    for (V v : {V::None, V::Play, V::Locked, V::NoBank, V::NotInBank, V::Unplayable}) {
        CHECK(std::string(shell::pack_voice_action(v)).size() > 0);
        CHECK_EQ(std::string(shell::pack_voice_reason(v)).empty(), v == V::Play);
    }
    CHECK_EQ(std::string(shell::pack_voice_action(V::Locked)), std::string("Locked"));
}

CM_TEST(ui_shell_textpack, a_speaker_label_never_claims_more_than_is_linked) {
    shell::PackSpeaker s;
    CHECK_FALSE(s.known());
    CHECK_EQ(s.label(), std::string());
    s.type = 67; s.id = 12; s.code = "abc.def";
    CHECK(s.known());
    CHECK_EQ(s.label(), std::string("Creature 12"));
    CHECK_EQ(s.label("Logan"), std::string("Logan (Creature 12)"));
    s.type = 199;
    CHECK_EQ(s.label(), std::string("Object 12"));
    s.type = 140;   // a line group is not a speaker
    CHECK_FALSE(s.known());
    CHECK_EQ(s.label(), std::string("Not known"));
    s = {};
    s.player = true;
    CHECK_EQ(s.label(), std::string("Player character"));
}

CM_TEST(ui_shell_textpack, a_voice_role_tells_race_and_sex_but_is_no_speaker) {
    shell::PackSpeaker s;
    s.type = 420; s.id = s.role = 12; s.race = 2; s.sex = 1;
    CHECK_FALSE(s.known());
    CHECK_EQ(s.voice(), std::string("human female"));
    CHECK_EQ(s.label(), std::string("Speaker not named (human female, voice 12)"));
    s.race = 0; s.sex = 0;
    CHECK_EQ(s.voice(), std::string("asura male"));
    s.race = 9;   // a race this build has no proven name for: only the number of the role
    CHECK_EQ(s.voice(), std::string());
    CHECK_EQ(s.label(), std::string("Speaker not named (voice 12)"));
    s.race = 4; s.sex = 2;   // a sex number that is not male or female
    CHECK_EQ(s.voice(), std::string());
    s.sex = 1; s.role = 0;   // two roles of one race and sex
    CHECK_EQ(s.label(), std::string("Speaker not named (sylvari female)"));
    s = {};
    s.player = true; s.race = 1; s.sex = 0;
    CHECK_EQ(s.label(), std::string("Player character (charr male)"));
    s = {};
    s.type = 140; s.several = true;
    CHECK_FALSE(s.known());
    CHECK_EQ(s.label(), std::string("More than one speaker"));
    s = {};
    s.name_text = 9001;   // a name that does not read: the caller says so, the label adds nothing
    CHECK(s.known());
    CHECK_EQ(s.label("Taimi"), std::string("Taimi"));
}

CM_TEST(ui_shell_textpack, a_group_with_a_voice_role_tells_the_voice_of_its_lines) {
    Content c;
    const uint32_t g = c.group(9, {500});
    c.ref(g + 72, c.role(31, 3, 1));
    const uint32_t bare = c.group(10, {501});
    (void)bare;
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const shell::PackSpeaker s = ix.find(500);
    CHECK_FALSE(s.known());
    CHECK_EQ(s.type, uint32_t{420});
    CHECK_EQ(s.role, uint32_t{31});
    CHECK_EQ(s.label(), std::string("Speaker not named (norn female, voice 31)"));
    CHECK_EQ(ix.find(501).label(), std::string("Not known"));   // a group without a role
    // A role object too short to hold its fields tells nothing.
    Content d;
    const uint32_t h = d.group(9, {500});
    d.ref(h + 72, d.add(420, 40));
    shell::SpeakerIndex iy;
    iy.add(0, d.pack);
    CHECK_EQ(iy.find(500).label(), std::string("Not known"));
}

CM_TEST(ui_shell_textpack, the_players_slot_makes_a_line_the_players_in_that_race_and_sex) {
    Content c;
    const uint32_t g = c.group(9, {500, 501});
    c.ref(g + 72, c.role(7, 2, 1));
    c.slot(175, g, 0, {Content::line(g, 0)});
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const shell::PackSpeaker s = ix.find(500);
    CHECK(s.player);
    CHECK(s.known());
    CHECK_EQ(s.label(), std::string("Player character (human female)"));
    // The group's other line is in no slot: the voice is told, the player is not claimed.
    CHECK_FALSE(ix.find(501).player);
    CHECK_EQ(ix.find(501).label(), std::string("Speaker not named (human female, voice 7)"));
}

CM_TEST(ui_shell_textpack, a_named_slot_names_its_lines_and_an_unnamed_one_does_not) {
    Content c;
    const uint32_t g = c.group(9, {500, 501, 502, 503});
    c.ref(g + 72, c.role(40, 1, 0));
    c.slot(176, g, 9001, {Content::line(g, 0), Content::line(g, 2), Content::line(g, 3)});
    c.slot(176, g, 0, {Content::line(g, 1), Content::line(g, 2)});
    c.slot(176, g, 9002, {Content::line(g, 3)});
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const shell::PackSpeaker named = ix.find(500);
    CHECK(named.known());
    CHECK_EQ(named.name_text, uint32_t{9001});
    CHECK_EQ(named.type, uint32_t{0});
    CHECK_EQ(named.label("Rytlock"), std::string("Rytlock"));
    CHECK_EQ(named.voice(), std::string("charr male"));
    // No name on the slot: only the voice.
    CHECK_FALSE(ix.find(501).known());
    CHECK_EQ(ix.find(501).label(), std::string("Speaker not named (charr male, voice 40)"));
    // A named and an unnamed slot: the name is not taken for both.
    CHECK_FALSE(ix.find(502).known());
    CHECK_EQ(ix.find(502).name_text, uint32_t{0});
    // Two different names: neither.
    CHECK_FALSE(ix.find(503).known());
    CHECK(ix.find(503).several);
    CHECK_EQ(ix.find(503).label(), std::string("More than one speaker"));
}

CM_TEST(ui_shell_textpack, a_creature_line_with_another_name_in_any_slot_keeps_the_doubt) {
    Content c;
    const uint32_t g = c.group(9, {500, 501, 502});
    const uint32_t npc = c.add(67, 408);
    c.put(npc + 40, 17);
    c.put(npc + 404, 8000);
    c.ref(npc + 24, g);
    c.slot(176, g, 9001, {Content::line(g, 0), Content::line(g, 1)});
    c.slot(176, g, 0, {Content::line(g, 0)});       // a slot without a name beside it
    c.slot(176, g, 9002, {Content::line(g, 1)});    // and one with a second name
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    CHECK_EQ(ix.find(500).other_name, uint32_t{9001});
    CHECK_EQ(shell::pack_who(ix.find(500), {}).label, std::string("More than one speaker"));
    CHECK_FALSE(shell::pack_who(ix.find(500), {}).known);
    CHECK(ix.find(501).several);
    CHECK_FALSE(shell::pack_who(ix.find(501), {}).known);
    CHECK_EQ(shell::pack_who(ix.find(502), {}).label, std::string("Creature 17"));   // no slot: as before
}

CM_TEST(ui_shell_textpack, a_pair_needs_the_slot_exactly_24_bytes_after_the_line) {
    Content c;
    const uint32_t g = c.group(9, {500, 501});
    // A slot whose data refers to a line and, 16 bytes on, to itself: not a pair.
    const uint32_t s = c.add(176, 80 + 88);
    c.ref(s + 40, g);
    c.put(s + 72, 9001);
    c.ref(s + 80, Content::line(g, 0));
    c.ref(s + 96, s);
    // A pair whose second half is a group, not a slot.
    const uint32_t t = c.add(176, 80 + 88);
    c.ref(t + 40, g);
    c.put(t + 72, 9002);
    c.ref(t + 80, Content::line(g, 1));
    c.ref(t + 104, g);
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    CHECK_FALSE(ix.find(500).known());
    CHECK_FALSE(ix.find(501).known());
    CHECK_EQ(ix.find(500).label(), std::string("Not known"));
}

CM_TEST(ui_shell_textpack, a_slot_in_another_pack_is_found_whichever_pack_is_read_first) {
    Content lines, script;
    const uint32_t g = lines.group(9, {500});
    lines.ref(g + 72, lines.role(5, 4, 0));
    script.add(1, 32);
    const uint32_t s = script.add(176, 80 + 88);
    script.ref(s + 40, g, true, 0);
    script.put(s + 72, 9001);
    script.ref(s + 80, Content::line(g, 0), true, 0);   // the line is in pack 0
    script.ref(s + 104, s);
    for (int order = 0; order < 2; ++order) {
        shell::SpeakerIndex ix;
        if (order) ix.add(2, script.pack);
        ix.add(0, lines.pack);
        if (!order) ix.add(2, script.pack);
        CHECK_EQ(ix.find(500).name_text, uint32_t{9001});
        CHECK_EQ(ix.find(500).voice(), std::string("sylvari male"));
    }
    // The same line reference read as a local one points into the script's own pack.
    Content local;
    local.add(1, 32);
    const uint32_t l = local.add(176, 80 + 88);
    local.put(l + 72, 9001);
    local.ref(l + 80, Content::line(g, 0));
    local.ref(l + 104, l);
    shell::SpeakerIndex other;
    other.add(0, lines.pack);
    other.add(2, local.pack);
    CHECK_FALSE(other.find(500).known());
}

CM_TEST(ui_shell_textpack, a_creature_brings_its_own_name_and_a_scene_name_comes_first) {
    Content c;
    const uint32_t g = c.group(9, {500});
    const uint32_t npc = c.add(67, 408);
    c.put(npc + 40, 77);
    c.put(npc + 404, 7000);
    c.ref(npc + 24, g);
    const uint32_t small = c.creature(78);   // too short to hold a name
    const uint32_t h = c.group(10, {501});
    c.ref(small + 24, h);
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    CHECK_EQ(ix.find(500).name_text, uint32_t{7000});
    CHECK_EQ(ix.find(500).label("Logan"), std::string("Logan (Creature 77)"));
    CHECK_EQ(ix.find(501).name_text, uint32_t{0});
    CHECK_EQ(ix.find(501).label(), std::string("Creature 78"));
    // One creature owns the group and every slot gives one other name id: the
    // creature stays the speaker, and the other name is kept to be read.
    c.slot(176, g, 9001, {Content::line(g, 0)});
    shell::SpeakerIndex iy;
    iy.add(0, c.pack);
    const shell::PackSpeaker both = iy.find(500);
    CHECK_EQ(both.type, uint32_t{67});
    CHECK_EQ(both.name_text, uint32_t{7000});
    CHECK_EQ(both.other_name, uint32_t{9001});
    const auto names = [](std::wstring own, std::wstring slot, bool slot_locked = false) {
        return [=](uint32_t id) {
            shell::PackName n;
            n.found = true;
            if (id == 7000) n.text = own;
            else if (slot_locked) n.locked = true;
            else n.text = slot;
            return n;
        };
    };
    // The two names read and differ: two speakers, neither claimed.
    shell::PackWho w = shell::pack_who(both, names(L"Logan", L"Rytlock"));
    CHECK_EQ(w.label, std::string("More than one speaker"));
    CHECK_FALSE(w.known);
    CHECK(w.dim);
    // The same words under two text ids (markup aside): one speaker.
    w = shell::pack_who(both, names(L"Logan", L"Logan[s]"));
    CHECK_EQ(w.label, std::string("Logan (Creature 77)"));
    CHECK(w.known);
    CHECK_FALSE(w.dim);
    // A name that does not read cannot be shown to be the same: neither is claimed.
    w = shell::pack_who(both, names(L"Logan", L"", true));
    CHECK_EQ(w.label, std::string("More than one speaker"));
    CHECK_FALSE(w.known);
    w = shell::pack_who(both, [](uint32_t) { return shell::PackName{}; });
    CHECK_EQ(w.label, std::string("More than one speaker"));
    // The slot's name is the creature's own text id: nothing to compare.
    Content same;
    const uint32_t g2 = same.group(9, {500});
    const uint32_t npc2 = same.add(67, 408);
    same.put(npc2 + 404, 7000);
    same.ref(npc2 + 24, g2);
    same.slot(176, g2, 7000, {Content::line(g2, 0)});
    shell::SpeakerIndex iz;
    iz.add(0, same.pack);
    CHECK_EQ(iz.find(500).other_name, uint32_t{0});
}

CM_TEST(ui_shell_textpack, a_name_loses_its_markup_and_null_is_no_name) {
    CHECK(shell::pack_clean_name(L"Mini Skimmer Pup[s]") == L"Mini Skimmer Pup");
    CHECK(shell::pack_clean_name(L"Floppy Fish[pl:\"Fish\"]") == L"Floppy Fish");
    CHECK(shell::pack_clean_name(L"[an]Elder[f:\"Elder\"] Ghost") == L"Elder Ghost");
    CHECK(shell::pack_clean_name(L"[null]").empty());
    CHECK(shell::pack_clean_name(L"  Taimi ") == L"Taimi");
    // Not markup: left alone, also when a bracket never closes.
    CHECK(shell::pack_clean_name(L"Golem [Mark II]") == L"Golem [Mark II]");
    CHECK(shell::pack_clean_name(L"Odd [pl:\"x") == L"Odd [pl:\"x");
    CHECK(shell::pack_clean_name(L"Odd [") == L"Odd [");

    const auto reads = [](const wchar_t* text) {
        return [text](uint32_t) {
            shell::PackName n;
            n.found = true;
            n.text = text;
            return n;
        };
    };
    shell::PackSpeaker creature;
    creature.type = 67; creature.id = 5; creature.name_text = 7000;
    CHECK_EQ(shell::pack_who(creature, reads(L"Mini Skimmer Pup[s]")).label, std::string("Mini Skimmer Pup (Creature 5)"));
    CHECK(shell::pack_who(creature, reads(L"Mini Skimmer Pup[s]")).name_reads);
    CHECK_EQ(shell::pack_who(creature, reads(L"[null]")).label, std::string("Creature 5"));
    CHECK_FALSE(shell::pack_who(creature, reads(L"[null]")).name_reads);
    // A slot whose name is "[null]" names nobody: the voice is all that is told.
    shell::PackSpeaker slot;
    slot.name_text = 9001; slot.role = 41; slot.race = 1; slot.sex = 0;
    const shell::PackWho w = shell::pack_who(slot, reads(L"[null]"));
    CHECK_EQ(w.label, std::string("Speaker not named (charr male, voice 41)"));
    CHECK_FALSE(w.known);
    CHECK(w.dim);
}

CM_TEST(ui_shell_textpack, an_encrypted_name_says_so_and_keeps_the_voice) {
    const auto locked = [](uint32_t) {
        shell::PackName n;
        n.found = true;
        n.locked = true;
        return n;
    };
    shell::PackSpeaker s;
    s.name_text = 9001; s.role = 41; s.race = 1; s.sex = 0;
    shell::PackWho w = shell::pack_who(s, locked);
    CHECK_EQ(w.label, std::string("Name is encrypted (charr male, voice 41)"));
    CHECK(w.known);         // a speaker is linked
    CHECK(w.dim);           // and the row does not show who
    CHECK(w.name_locked);
    CHECK_FALSE(w.name_reads);
    s.race = 9;             // a race with no proven name
    CHECK_EQ(shell::pack_who(s, locked).label, std::string("Name is encrypted (voice 41)"));
    s.role = 0;             // no voice told: the text id is what is left to say
    CHECK_EQ(shell::pack_who(s, locked).label, std::string("Name is encrypted (text 9001)"));
    // No text file for the name at all reads the same way.
    CHECK_EQ(shell::pack_who(s, [](uint32_t) { return shell::PackName{}; }).label,
             std::string("Name is encrypted (text 9001)"));
    // A creature whose name is encrypted is still shown, by its number.
    shell::PackSpeaker c;
    c.type = 67; c.id = 12; c.name_text = 7000;
    w = shell::pack_who(c, locked);
    CHECK_EQ(w.label, std::string("Creature 12"));
    CHECK(w.known);
    CHECK_FALSE(w.dim);
    // The player and a name that reads are shown.
    shell::PackSpeaker p;
    p.player = true; p.race = 2; p.sex = 1;
    CHECK_FALSE(shell::pack_who(p, locked).dim);
    CHECK_EQ(shell::pack_who(p, locked).label, std::string("Player character (human female)"));
}

CM_TEST(ui_shell_textpack, a_voice_search_takes_the_whole_number) {
    uint32_t role = 0;
    CHECK(shell::pack_voice_query(L"voice 40", role));
    CHECK_EQ(role, uint32_t{40});
    CHECK(shell::pack_voice_query(L"  Voice   7  ", role));
    CHECK_EQ(role, uint32_t{7});
    for (const wchar_t* no : {L"voice", L"voice ", L"voice40", L"voices 40", L"voice 40x", L"voice 4 0", L"a voice 40",
                              L"voice -4", L"voice 99999999999", L""})
        CHECK_FALSE(shell::pack_voice_query(no, role));
}

CM_TEST(ui_shell_textpack, voice_search_known_only_and_unlinked_rows_through_the_browser) {
    // Lines 500-503 in four groups: voice 40 (unnamed slot), voice 400 (unnamed slot),
    // voice 40 again as the player's, and voice 4. Line 504 is in nothing.
    Content c;
    const uint32_t r40 = c.role(40, 1, 0), r400 = c.role(400, 2, 1), r4 = c.role(4, 3, 1);
    const uint32_t a = c.group(1, {500}), b2 = c.group(2, {501}), p = c.group(3, {502}), d = c.group(4, {503});
    c.ref(a + 72, r40);
    c.ref(b2 + 72, r400);
    c.ref(p + 72, r40);
    c.ref(d + 72, r4);
    c.slot(176, a, 0, {Content::line(a, 0)});
    c.slot(176, b2, 0, {Content::line(b2, 0)});
    c.slot(175, p, 0, {Content::line(p, 0)});
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);

    shell::PackBrowser b;
    b.open(txtv({{500, 10}, {501, 11}, {502, 12}, {503, 13}, {504, 14}}), "", never);
    b.use_speakers(ix);
    shell::PackPage page = b.page({}, never);
    CHECK_EQ(page.rows.size(), size_t{5});
    if (page.rows.size() != 5) return;
    CHECK_EQ(page.rows[0].speaker, std::string("Speaker not named (charr male, voice 40)"));
    CHECK(page.rows[0].speaker_dim);
    CHECK_EQ(page.rows[2].speaker, std::string("Player character (charr male)"));
    CHECK_FALSE(page.rows[2].speaker_dim);
    // Every pack read, and nothing links the line: said as such.
    CHECK_EQ(page.rows[4].speaker, std::string("No speaker link in the game data"));
    CHECK(page.rows[4].speaker_dim);
    CHECK(page.known_counted);
    CHECK_EQ(page.known, size_t{1});
    CHECK_EQ(shell::pack_known_label(page), std::string("Known speakers only (1)"));

    // "voice 40": the two lines of role 40, the player's too; not 400, not 4.
    shell::PackRequest find;
    find.search = L"voice 40";
    page = b.page(find, never);
    CHECK_EQ(page.total, size_t{2});
    if (page.rows.size() == 2) {
        CHECK_EQ(page.rows[0].id, uint32_t{500});
        CHECK_EQ(page.rows[1].id, uint32_t{502});
    }
    find.search = L"voice 400";
    CHECK_EQ(b.page(find, never).total, size_t{1});
    find.search = L"voice 4";
    page = b.page(find, never);
    CHECK_EQ(page.total, size_t{1});
    if (page.rows.size() == 1) CHECK_EQ(page.rows[0].id, uint32_t{503});
    find.search = L"voice 41";
    CHECK_EQ(b.page(find, never).total, size_t{0});
    // Other words still search the label as text.
    find.search = L"charr male";
    CHECK_EQ(b.page(find, never).total, size_t{2});

    // Known speakers only: the player's line alone; with a search, both must hold.
    shell::PackRequest known;
    known.known_only = true;
    page = b.page(known, never);
    CHECK(page.known_only);
    CHECK_EQ(page.total, size_t{1});
    CHECK_EQ(page.all, size_t{5});
    if (page.rows.size() == 1) CHECK_EQ(page.rows[0].id, uint32_t{502});
    CHECK_EQ(shell::pack_summary(page), std::string("Lines 1 to 1 of 1 that match (5 in all)"));
    known.search = L"voice 400";
    CHECK_EQ(b.page(known, never).total, size_t{0});
    page = b.page({}, never);   // switched off: every line again
    CHECK_FALSE(page.known_only);
    CHECK_EQ(page.total, size_t{5});

    // A pack that did not read: the link may be in it, so "Not known", with a note.
    shell::PackBrowser broken;
    broken.open(txtv({{504, 14}}), "", never);
    broken.use_speakers(ix, 1, 1);
    page = broken.page({}, never);
    if (page.rows.size() == 1) CHECK_EQ(page.rows[0].speaker, std::string("Not known"));
    CHECK_EQ(std::string(shell::pack_unlinked(true, false, 31, 1)), std::string("Not known"));
    CHECK_EQ(std::string(shell::pack_unlinked(true, false, 0, 0)), std::string("Not known"));
    CHECK_EQ(std::string(shell::pack_unlinked(true, true, 32, 0)), std::string("Not known"));
    CHECK_EQ(std::string(shell::pack_unlinked(false, false, 0, 0)), std::string("Loading..."));
    CHECK_EQ(std::string(shell::pack_unlinked(true, false, 32, 0)), std::string("No speaker link in the game data"));
    // Before a count there is none to show.
    CHECK_EQ(shell::pack_known_label(shell::PackPage{}), std::string("Known speakers only"));
}

CM_TEST(ui_shell_textpack, repeated_references_in_a_script_cost_no_squared_time) {
    // A damaged script: one line reference and one slot reference, each read 40,000
    // times. The pair counts once, and the walk stays short (it took 2.3 s for 4,000).
    Content c;
    const uint32_t g = c.group(9, {500});
    const uint32_t s = c.add(176, 80 + 88);
    c.ref(s + 40, g);
    c.put(s + 72, 9001);
    c.put(s + 80, Content::line(g, 0));
    c.put(s + 104, s);
    auto& refs = c.pack.objects.back().refs;
    for (int i = 0; i < 40000; ++i) refs.push_back({80, 0, Content::line(g, 0), false});
    for (int i = 0; i < 40000; ++i) refs.push_back({104, 0, s, false});
    const auto t0 = std::chrono::steady_clock::now();
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    CHECK(seconds < 5.0);
    CHECK_EQ(ix.find(500).name_text, uint32_t{9001});
}

CM_TEST(ui_shell_textpack, a_line_group_owned_by_one_creature_names_it) {
    Content c;
    const uint32_t g = c.group(9, {500, 501});
    const uint32_t npc = c.creature(77);
    c.ref(npc + 24, g);
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const shell::PackSpeaker s = ix.find(500);
    CHECK_EQ(s.type, uint32_t{67});
    CHECK_EQ(s.id, uint32_t{77});
    CHECK_EQ(ix.find(501).id, uint32_t{77});
    CHECK_FALSE(ix.find(502).known());   // not a line of any group
    CHECK_EQ(ix.find(502).label(), std::string());
}

CM_TEST(ui_shell_textpack, a_line_group_two_creatures_share_names_neither) {
    Content c;
    const uint32_t g = c.group(9, {500});
    c.ref(c.creature(77) + 24, g);
    c.ref(c.creature(78) + 24, g);
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const shell::PackSpeaker s = ix.find(500);
    CHECK_FALSE(s.known());
    CHECK_EQ(s.label(), std::string("Not known"));
}

CM_TEST(ui_shell_textpack, a_text_in_several_groups_needs_one_owner_for_all) {
    Content c;
    const uint32_t a = c.group(9, {500, 501, 502}), b = c.group(10, {500}), d = c.group(11, {501});
    c.group(12, {502});   // no owner
    const uint32_t first = c.creature(77), second = c.creature(78);
    c.ref(first + 24, a);
    c.ref(first + 32, b);
    c.ref(second + 24, d);
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    CHECK_EQ(ix.find(500).id, uint32_t{77});      // both groups are 77's
    CHECK_FALSE(ix.find(501).known());            // 77's and 78's
    CHECK_FALSE(ix.find(502).known());            // 77's and nobody's
}

CM_TEST(ui_shell_textpack, a_creature_in_another_pack_owns_the_group_by_its_pack_number) {
    Content a, b;
    const uint32_t g = a.group(9, {500});
    b.add(1, 32);   // so the creature is not at the group's offset
    const uint32_t npc = b.creature(31);
    b.ref(npc + 24, g, true, 0);   // external: pack 0
    shell::SpeakerIndex ix;
    ix.add(0, a.pack);
    ix.add(3, b.pack);
    CHECK_EQ(ix.find(500).id, uint32_t{31});
    // The same reference as a local one points into its own pack: no owner.
    Content local;
    local.add(1, 32);
    local.ref(local.creature(31) + 24, g);
    shell::SpeakerIndex other;
    other.add(0, a.pack);
    other.add(3, local.pack);
    CHECK_FALSE(other.find(500).known());
}

CM_TEST(ui_shell_textpack, a_scene_gives_each_line_its_cast_member) {
    Content c;
    const uint32_t npc = c.creature(77);
    // A scene (type 41): lines at +56 (96 bytes each), cast at +72 (72 bytes each).
    const uint32_t s = c.add(41, 88 + 2 * 96 + 2 * 72);
    const uint32_t lines = s + 88, cast = lines + 2 * 96;
    c.ref(s + 56, lines);
    c.put(s + 64, 2);
    c.ref(s + 72, cast);
    c.put(s + 80, 2);
    c.put(lines + 16, 0);       c.put(lines + 20, 600);        // line 0: cast 0
    c.put(lines + 96 + 16, 1);  c.put(lines + 96 + 20, 601);   // line 1: cast 1
    c.put(cast, 0);             c.ref(cast + 16, npc);  c.put(cast + 24, 9001);
    c.put(cast + 72, 1);        c.put(cast + 72 + 8, 5); c.put(cast + 72 + 12, 2);   // the player's slot
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    const shell::PackSpeaker a = ix.find(600);
    CHECK_EQ(a.type, uint32_t{67});
    CHECK_EQ(a.id, uint32_t{77});
    CHECK_EQ(a.name_text, uint32_t{9001});
    CHECK(ix.find(601).player);
    CHECK_EQ(ix.find(601).label(), std::string("Player character"));
    // The same slot with a name of its own is not called the player.
    c.put(cast + 72 + 24, 9002);
    shell::SpeakerIndex named;
    named.add(0, c.pack);
    CHECK_FALSE(named.find(601).player);
    CHECK_EQ(named.find(601).name_text, uint32_t{9002});
}

CM_TEST(ui_shell_textpack, a_scene_with_counts_past_its_object_links_nothing) {
    Content c;
    const uint32_t s = c.add(41, 88 + 96 + 72);
    c.ref(s + 56, s + 88);
    c.put(s + 64, 4000000);   // lines past the object
    c.ref(s + 72, s + 88 + 96);
    c.put(s + 80, 1);
    c.put(s + 88 + 20, 600);
    shell::SpeakerIndex ix;
    ix.add(0, c.pack);
    CHECK_EQ(ix.lines(), size_t{0});
    // A group whose line count runs past the pack stops at the pack's end.
    Content d;
    const uint32_t g = d.group(9, {500});
    d.put(g + 48, 0xFFFFFFFFu);
    shell::SpeakerIndex iy;
    iy.add(0, d.pack);
    CHECK_EQ(iy.lines(), size_t{1});
}

CM_TEST(ui_shell_textpack, a_voice_table_lists_its_lines_without_an_archive) {
    shell::PackBrowser b;
    b.open(txtv({{10, 100}, {11, 0}, {12, 125}}), "", never);
    shell::PackPage p = b.page({}, never);
    CHECK_FALSE(b.speakers_ready());
    CHECK_EQ(p.rows.size(), size_t{3});
    if (p.rows.size() == 3) CHECK_EQ(p.rows[0].speaker, std::string("Loading..."));   // not read yet: not guessed
    b.load_speakers([] { return true; });   // cancelled: still unread
    CHECK_FALSE(b.speakers_ready());
    b.load_speakers(never);
    CHECK(b.speakers_ready());
    p = b.page({}, never);
    CHECK_FALSE(p.manifest);
    CHECK_FALSE(p.variants);
    CHECK_EQ(p.total, size_t{3});
    CHECK_EQ(p.rows.size(), size_t{3});
    if (p.rows.size() != 3) return;
    CHECK_EQ(p.rows[0].id, uint32_t{10});      // the first column is the textId
    CHECK_EQ(p.rows[0].voice, uint32_t{100});
    CHECK_EQ(p.rows[2].voice, uint32_t{125});
    // Nothing is made up: no text, no speaker, no sound, each said plainly.
    CHECK(p.rows[0].line == L"No text file");
    CHECK(p.rows[0].dim);
    CHECK_EQ(p.rows[0].speaker, std::string("Not known"));
    CHECK(p.rows[0].speaker_dim);
    CHECK_EQ(p.rows[0].action, std::string("No sound"));
    CHECK_FALSE(p.rows[0].enabled);
    CHECK_FALSE(p.rows[0].reason.empty());
    CHECK_EQ(p.rows[1].action, std::string("No voice"));
    CHECK(p.note.find("voice bank index") != std::string::npos);
    CHECK(b.voice_state(100) == shell::PackVoice::NoBank);
    castlemist::snd::Pcm pcm;
    CHECK_FALSE(b.decode(100, pcm));

    // Go to id, and what is said when it is not there or not a number.
    shell::PackRequest r;
    r.target = "12";
    p = b.page(r, never);
    CHECK_EQ(p.start, size_t{2});
    CHECK_EQ(p.rows.size(), size_t{1});
    r.target = "99";
    p = b.page(r, never);
    CHECK_EQ(p.start, size_t{0});
    CHECK_EQ(p.note, std::string("Text ID 99 is not in this file."));
    r.target = "12x";
    p = b.page(r, never);
    CHECK_EQ(p.note, std::string("Type a text ID as a number."));

    // A search no line answers.
    r = {};
    r.search = L"caverns";
    p = b.page(r, never);
    CHECK(p.searched);
    CHECK_EQ(p.total, size_t{0});
    CHECK_EQ(p.all, size_t{3});
    CHECK(p.rows.empty());
    // A start past the end goes back to the top.
    r = {};
    r.start = 500;
    p = b.page(r, never);
    CHECK_EQ(p.start, size_t{0});
}

CM_TEST(ui_shell_textpack, pages_hold_one_hundred_lines) {
    std::vector<std::pair<uint32_t, uint32_t>> rows;
    for (uint32_t i = 0; i < 250; ++i) rows.push_back({1000 + i, 0});
    shell::PackBrowser b;
    b.open(txtv(rows), "", never);
    shell::PackRequest r;
    const shell::PackPage first = b.page(r, never);
    CHECK_EQ(first.rows.size(), shell::kPackPage);
    r.start = 200;
    const shell::PackPage p = b.page(r, never);
    CHECK_EQ(p.rows.size(), size_t{50});
    CHECK_EQ(p.rows.front().id, uint32_t{1200});
    // A cancelled page is empty and names no language.
    const shell::PackPage cut = b.page(r, [] { return true; });
    CHECK(cut.rows.empty());
    CHECK(cut.languages.empty());
}

CM_TEST(ui_shell_textpack, a_variant_table_lists_each_distinct_voice_once) {
    shell::PackBrowser b;
    b.open(txtV({{100, {5, 6, 5, 6, 5, 6}}, {200, {}}, {300, {7}}}), "", never);
    const shell::PackPage p = b.page({}, never);
    CHECK(p.variants);
    CHECK_EQ(p.rows.size(), size_t{4});
    if (p.rows.size() != 4) return;
    CHECK_EQ(p.rows[0].id, uint32_t{100});
    CHECK_EQ(p.rows[0].voice, uint32_t{5});
    CHECK_EQ(p.rows[1].id, uint32_t{100});
    CHECK_EQ(p.rows[1].voice, uint32_t{6});
    CHECK_EQ(p.rows[2].id, uint32_t{200});   // a record with no voice still shows
    CHECK_EQ(p.rows[2].voice, uint32_t{0});
    CHECK_EQ(p.rows[2].action, std::string("No voice"));
    CHECK_EQ(p.rows[3].voice, uint32_t{7});
    const shell::PackCounts c = b.count(1, never);
    CHECK_EQ(c.lines, size_t{4});
    CHECK_EQ(c.texts, size_t{3});
    CHECK_EQ(c.voiced, size_t{3});
    CHECK_EQ(c.speaker, size_t{0});
    CHECK_EQ(c.banked, size_t{0});
    CHECK_EQ(c.checked, size_t{4});
    CHECK_EQ(c.absent, size_t{4});
    CHECK_EQ(c.no_bank, size_t{3});   // the fourth has no voice id at all
}

CM_TEST(ui_shell_textpack, a_manifest_lists_every_id_of_the_language_picked) {
    shell::PackBrowser b;
    b.open(txtm(1024, {{7001, 0, 7003}, {}, {7101}}), "", never);
    shell::PackPage p = b.page({}, never);
    CHECK(p.manifest);
    CHECK_EQ(p.languages.size(), size_t{2});   // the empty language is not offered
    CHECK_EQ(p.total, size_t{3 * 1024});
    CHECK_EQ(p.rows.size(), shell::kPackPage);
    CHECK_EQ(p.rows[0].file, uint32_t{7001});
    CHECK(p.rows[0].line == L"Text file not in the archive");   // no archive here
    CHECK_FALSE(p.rows[0].enabled);
    CHECK(p.rows[0].speaker.empty());

    shell::PackRequest r;
    r.target = "1500";    // in the block whose filename is null
    p = b.page(r, never);
    CHECK_EQ(p.start, size_t{1500});
    CHECK_EQ(p.rows[0].id, uint32_t{1500});
    CHECK_EQ(p.rows[0].file, uint32_t{0});
    CHECK(p.rows[0].line == L"No text file");
    r.target = "2048";
    p = b.page(r, never);
    CHECK_EQ(p.rows[0].file, uint32_t{7003});
    r.target = "3072";
    p = b.page(r, never);
    CHECK_EQ(p.note, std::string("Text ID 3072 is not in this file."));

    r = {};
    r.language = 1;       // the second language offered: slot 2
    p = b.page(r, never);
    CHECK_EQ(p.language, 1);
    CHECK_EQ(p.total, size_t{1024});
    CHECK_EQ(p.rows[0].file, uint32_t{7101});
    r.language = 7;       // not offered: the first
    p = b.page(r, never);
    CHECK_EQ(p.language, 0);
}

CM_TEST(ui_shell_textpack, files_that_do_not_read_say_so) {
    const auto throws = [](const std::vector<uint8_t>& bytes) {
        shell::PackBrowser b;
        try {
            b.open(bytes, "", never);
        } catch (const std::runtime_error& e) {
            return std::string(e.what());
        }
        return std::string();
    };
    CHECK_FALSE(throws({}).empty());
    CHECK_FALSE(throws({'P', 'F', 5, 0, 0, 0, 12, 0, 'A', 'B', 'N', 'K'}).empty());
    // A row count past the file.
    std::vector<uint8_t> v = txtv({{10, 100}, {11, 101}});
    v[12 + 16] = 0xFF; v[12 + 17] = 0xFF; v[12 + 18] = 0xFF;
    CHECK(throws(v).find("voice table") != std::string::npos);
    // Every cut of each file either reads or says why: never a crash or a read past the end.
    for (const std::vector<uint8_t>& whole :
         {txtv({{10, 100}, {11, 101}}), txtV({{100, {5, 6}}, {200, {7}}}), txtm(1024, {{7001, 7002}, {7101}})}) {
        for (size_t n = 0; n < whole.size(); ++n) {
            std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<ptrdiff_t>(n));
            shell::PackBrowser b;
            try {
                b.open(cut, "", never);
                b.page({}, never);
            } catch (const std::runtime_error&) {
            }
        }
    }
    // More variants than the view holds for one line.
    CHECK(throws(txtV({{100, std::vector<uint32_t>(shell::kMaxPackVariants + 1, 5)}})).find("too large") != std::string::npos);
    // A manifest whose id range is past the limit.
    CHECK(throws(txtm(0x40000000u, {{7001, 7002, 7003}})).find("too large") != std::string::npos);
    CHECK(throws(txtm(1024, {{}, {}})).find("no text files") != std::string::npos);
}
