/// @file
/// @brief The Character Ripper's Dress up controller (castlemist/ui/shell_dress.h) without a Gw2.dat:
///        its looks and their file, and "Only skins I own" on canned API answers.
///
/// What a look puts on is test_armor_dress.cpp's and, on real data, test_ui_char_editor_dat.cpp's.

#include "test_framework.h"

#include "castlemist/ui/shell_dress.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

namespace ch = castlemist::character;
using castlemist::ui::shell::DressTool;

namespace {

struct ScratchDir {
    std::filesystem::path dir = std::filesystem::temp_directory_path() / ("cm_test_dress_" + std::to_string(GetCurrentProcessId()));
    ScratchDir() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", dir.wstring().c_str());
    }
    ~ScratchDir() {
        SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", nullptr);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

struct CannedHttp final : ch::HttpClient {
    bool unlocks;
    int* asked;
    CannedHttp(bool may, int* count) : unlocks(may), asked(count) {}
    ch::HttpResponse get(const std::string& url, const ch::Headers&) override {
        ++*asked;
        ch::HttpResponse r;
        r.status = 200;
        if (url.find("tokeninfo") != std::string::npos)
            r.body = std::string(R"({"id":"x","name":"k","permissions":["account","characters")") + (unlocks ? R"(,"unlocks")" : "") + "]}";
        else r.body = "[17, 129]";
        return r;
    }
};

ch::CharacterManifest somebody() {
    ch::CharacterManifest m;
    m.name = "Somebody";
    m.race = "Human";
    m.gender = "Female";
    return m;
}

bool pump_until(const std::function<bool()>& done) {
    for (const DWORD start = GetTickCount(); !done(); Sleep(2)) {
        if (GetTickCount() - start > 10000) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return true;
}

} // namespace

CM_TEST(shell_dress, looks_are_saved_renamed_and_deleted_by_character) {
    ScratchDir scratch;
    const ch::CharacterManifest who = somebody();
    DressTool t(DressTool::Host{});
    t.save_look("A");
    CHECK(t.note() == "Pick a character first.");
    t.set_character(&who);
    CHECK_EQ(t.slots().size(), castlemist::armor::kDressSlots.size() + 1);   // and the infusion
    t.save_look("A");
    CHECK(t.note().find("Nothing is changed") == 0);

    t.set_outfit(17);
    CHECK(t.changed() && t.look_dirty());
    CHECK(t.slots()[castlemist::armor::kDressSlots.size() - 1].changed);
    CHECK(!t.blocker().empty());   // no game pieces here: an export would miss the look
    t.save_look("  A ");
    CHECK_EQ(t.look_name(), std::string("A"));
    CHECK(!t.look_dirty());
    t.set_outfit(18);
    t.save_look("B");
    CHECK_EQ(t.looks().size(), size_t{2});

    // The place of another look is taken on the second click only.
    t.save_look("A");
    CHECK(t.note().find("Click Save again") != std::string::npos);
    CHECK_EQ(t.look_name(), std::string("B"));
    t.save_look("A");
    CHECK_EQ(t.look_name(), std::string("A"));
    t.rename_look("B");
    CHECK(t.note().find("already") != std::string::npos);
    t.rename_look("C");
    CHECK_EQ(t.look_name(), std::string("C"));

    t.reset_all();
    CHECK(!t.changed() && t.blocker().empty() && t.look_name().empty());
    t.load_look("B");
    CHECK_EQ(t.outfit(), 18u);
    t.delete_look();
    CHECK_EQ(t.looks().size(), size_t{2});
    t.delete_look();
    CHECK_EQ(t.looks().size(), size_t{1});

    // Another character has its own looks and comes as it is.
    ch::CharacterManifest other = who;
    other.name = "Another";
    t.set_character(&other);
    CHECK(!t.changed());
    CHECK(t.looks().empty());
    CHECK(!std::filesystem::exists(scratch.dir / "character_looks.json"));   // Edit look's file is not ours
}

CM_TEST(shell_dress, a_change_to_the_look_takes_the_question_back) {
    ScratchDir scratch;
    const ch::CharacterManifest who = somebody();
    DressTool t(DressTool::Host{});
    t.set_character(&who);
    t.set_outfit(17);
    t.save_look("A");
    t.set_outfit(18);
    t.save_look("B");
    t.save_look("A");                 // asks
    t.set_outfit(19);
    t.save_look("A");                 // asks again
    CHECK_EQ(t.look_name(), std::string("B"));
    CHECK(t.note().find("Click Save again") != std::string::npos);
    t.set_outfit_helm(false);
    t.save_look("A");
    CHECK_EQ(t.look_name(), std::string("B"));
    t.load_look("A");
    CHECK_EQ(t.outfit(), 17u);        // never replaced
    t.delete_look();
    t.set_outfit(20);
    t.delete_look();
    CHECK_EQ(t.looks().size(), size_t{2});
}

CM_TEST(shell_dress, a_failed_fetch_keeps_the_unsaved_look) {
    ScratchDir scratch;
    const ch::CharacterManifest who = somebody();
    DressTool t(DressTool::Host{});
    t.set_character(&who);
    t.set_outfit(17);
    t.save_look("A");
    t.set_outfit(18);
    t.set_character(nullptr);
    CHECK(!t.changed());
    t.set_character(&who);
    CHECK_EQ(t.outfit(), 18u);
    CHECK_EQ(t.look_name(), std::string("A"));
    CHECK(t.changed() && t.look_dirty());
    t.set_character(nullptr);
    ch::CharacterManifest other = who;
    other.name = "Another";
    t.set_character(&other);
    CHECK(!t.changed() && t.look_name().empty());
}

CM_TEST(shell_dress, a_damaged_look_file_is_not_written_over) {
    ScratchDir scratch;
    const std::filesystem::path file = ch::default_dress_file();
    CHECK(std::filesystem::equivalent(file.parent_path(), scratch.dir));
    { std::ofstream(file, std::ios::binary) << "{ broken"; }
    const ch::CharacterManifest who = somebody();
    DressTool t(DressTool::Host{});
    t.set_character(&who);
    t.set_outfit(17);
    t.save_look("A");
    CHECK(t.note().find("cannot be read") != std::string::npos);
    std::string error;
    CHECK(t.looks(&error).empty());
    CHECK(error.find("cannot be read") != std::string::npos);
    std::ifstream in(file, std::ios::binary);
    const std::string kept((std::istreambuf_iterator<char>(in)), {});
    CHECK_EQ(kept, std::string("{ broken"));
}

CM_TEST(shell_dress, owned_skins_are_asked_for_once_and_need_the_permission) {
    ScratchDir scratch;
    const ch::CharacterManifest who = somebody();
    int asked = 0;
    bool may = false;
    std::string key = "NOT-A-REAL-KEY-1";
    const auto host = [&] {
        DressTool::Host h;
        h.http = [&]() -> std::unique_ptr<ch::HttpClient> { return std::make_unique<CannedHttp>(may, &asked); };
        h.key = [&] { return key; };
        return h;
    };
    {
        DressTool t(host());
        t.set_character(&who);
        CHECK_EQ(asked, 0);   // not before the box is ticked
        t.set_owned_only(true);
        CHECK(t.owned_busy());
        CHECK(pump_until([&] { return !t.owned_busy(); }));
        CHECK(!t.owned_only());
        CHECK(t.note().find("\"unlocks\"") != std::string::npos);
        CHECK_EQ(asked, 1);   // and the skins were not asked for

        may = true;
        key = "NOT-A-REAL-KEY-2";
        t.set_owned_only(true);
        CHECK(pump_until([&] { return !t.owned_busy(); }));
        CHECK(t.owned_only());
        CHECK_EQ(asked, 4);
        t.set_owned_only(false);
        CHECK(!t.owned_only());
    }
    // Another window, the same key: no second asking. Nothing of it is on disk.
    DressTool t(host());
    t.set_character(&who);
    t.set_owned_only(true);
    CHECK(t.owned_only() && !t.owned_busy());
    CHECK_EQ(asked, 4);
    CHECK(std::filesystem::is_empty(scratch.dir));
}

CM_TEST(shell_dress, the_infusion_is_a_row_of_its_own_and_goes_with_the_look) {
    ScratchDir scratch;
    // A look from before there were infusions, as an older Castlemist wrote it.
    std::ofstream(scratch.dir / "dress_looks.json", std::ios::binary)
        << R"({"version": 1, "looks": {"Somebody": {"Old": {"slots": {"Outfit": {"skin": 17}}}}}})";
    const ch::CharacterManifest who = somebody();
    DressTool t(DressTool::Host{});
    t.set_character(&who);
    const int row = static_cast<int>(castlemist::armor::kDressSlots.size());
    CHECK_EQ(t.slots().back().label, std::string("Infusion"));
    CHECK(t.slots().back().empty && !t.slots().back().changed);
    t.select_slot(row);
    CHECK_EQ(t.slot(), row);
    CHECK_EQ(t.slot_label(), std::string("Infusion"));
    CHECK(!t.slot_worn() && !t.slot_changed() && !t.changed());
    for (const DressTool::DyeBox& d : t.dyes()) CHECK(!d.used);

    t.load_look("Old");
    CHECK_EQ(t.outfit(), 17u);
    CHECK(t.slots().back().empty);
    CHECK(!t.look_dirty());

    ch::DressStore store;
    std::string error;
    CHECK(store.load(scratch.dir / "dress_looks.json", &error));
    ch::DressLook glow;
    glow.infusion = 79639;
    store.set("Somebody", "Glow", glow);
    CHECK(store.save(scratch.dir / "dress_looks.json", &error));
    t.load_look("Glow");
    CHECK(t.changed() && t.slot_worn() && t.slot_changed());
    CHECK(!t.slots().back().empty && t.slots().back().changed);
    CHECK_EQ(t.slots().back().skin, std::string("Infusion 79639"));   // no names here
    CHECK_EQ(t.looks().size(), size_t{2});
    t.reset_all();
    CHECK(t.slots().back().empty);

    // A character that wears one starts with it; "None" and Reset work from there.
    ch::CharacterManifest own = who;
    own.infusion = 88522;
    t.set_character(&own);
    t.select_slot(row);
    CHECK(!t.changed() && !t.slot_changed() && t.slot_worn());
    CHECK_EQ(t.slots().back().skin, std::string("Infusion 88522"));
    t.load_look("Glow");
    CHECK(t.slot_changed());
    CHECK_EQ(t.slots().back().skin, std::string("Infusion 79639"));
    t.reset_all();
    CHECK_EQ(t.slots().back().skin, std::string("Infusion 88522"));

    // Another tab that wears the picked one: no change any more.
    t.load_look("Glow");
    own.infusion = 79639;
    t.set_character(&own);
    CHECK(!t.slot_changed() && t.slot_worn());
}

CM_TEST(shell_dress, the_guild_emblem_goes_with_the_look_and_comes_back) {
    ScratchDir scratch;
    ch::CharacterManifest who = somebody();
    DressTool t(DressTool::Host{});
    t.set_character(&who);
    CHECK(!t.takes_emblem() && !t.emblem().any() && !t.emblem_changed());
    ch::ManifestPiece cape;
    cape.slot = "Backpack";
    cape.skin_id = 9051;
    cape.status = ch::PieceStatus::Ok;
    who.pieces = {cape};
    who.emblem = {2, 40, {1, 2, 3}, 0};   // the guild's own
    t.set_character(&who);
    CHECK(t.takes_emblem() && t.emblem() == who.emblem && !t.emblem_changed());

    const ch::GuildEmblem made{3, 41, {4, 5, 6}, 1};
    ch::DressStore store;
    ch::DressLook mine, none;
    std::string error;
    mine.emblem = made;
    none.emblem = ch::GuildEmblem{};
    store.set("Somebody", "Mine", mine);
    store.set("Somebody", "None", none);
    CHECK(store.save(scratch.dir / "dress_looks.json", &error));
    t.load_look("Mine");
    CHECK(t.emblem_changed() && t.changed());
    t.load_look("None");
    CHECK(t.emblem_changed() && t.changed());
    // Another tab whose guild has the emblem picked: no change any more.
    t.load_look("Mine");
    who.emblem = made;
    t.set_character(&who);
    CHECK(!t.emblem_changed() && t.emblem() == made);
    t.reset_all();
    CHECK(t.emblem() == made);
}
