/// @file
/// @brief The file of the "Dress up" looks (dress_store.h).

#include "test_framework.h"

#include "castlemist/character/dress_store.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace castlemist::character;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const char* test) {
    fs::path d = fs::temp_directory_path() / (std::string("cm_test_dress_") + test);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

DressLook look() {
    DressLook l;
    l.set("Coat", {6533u, {0, 473, kDyeOwnColor, 0}});
    l.set("WeaponA2", {0u, {}});
    l.set("Outfit", {17u, {}});
    l.outfit_helm = false;
    return l;
}

} // namespace

CM_TEST(dress_store, looks_come_back_as_saved) {
    const fs::path file = scratch("round") / "dress_looks.json";
    DressStore s;
    std::string err;
    CHECK(s.load(file, &err));   // no file yet
    CHECK(s.names("Aria Test").empty());
    s.set("Aria Test", "Night", look());
    s.set("Aria Test", "Day", {});
    s.set("Böla \"B\"", "Night", {});
    CHECK(s.save(file, &err));
    DressStore back;
    CHECK(back.load(file, &err));
    CHECK(back == s);
    CHECK(back.get("Aria Test", "Night") == look());
    CHECK_EQ(back.names("Aria Test").size(), size_t(2));
    fs::remove_all(file.parent_path());
}

CM_TEST(dress_store, a_damaged_file_is_told_and_changes_nothing) {
    const fs::path file = scratch("damaged") / "dress_looks.json";
    for (const char* text : {"{\"version\": 1, \"looks\": {\"A\"", "[]", "{\"version\": 2, \"looks\": {}}",
                             "{\"version\": 1, \"looks\": {\"A\": {\"B\": {\"slots\": {\"Coat\": {\"skin\": \"x\"}}}}}}",
                             "{\"version\": 1, \"looks\": {\"A\": {\"B\": {\"slots\": {\"Coat\": {\"skin\": -4}}}}}}",
                             "{\"version\": 1, \"looks\": {\"A\": {\"B\": {\"slots\": {\"Coat\": {\"dyes\": [1,2,3,4,5]}}}}}}",
                             "{\"version\": 1, \"looks\": {\"A\": 5}}"}) {
        std::ofstream(file, std::ios::binary) << text;
        DressStore s;
        s.set("A", "Mine", look());
        const DressStore before = s;
        std::string err;
        CHECK(!s.load(file, &err));
        CHECK(!err.empty());
        CHECK(s == before);
        std::ifstream f(file, std::ios::binary);
        CHECK_EQ(std::string(std::istreambuf_iterator<char>(f), {}), std::string(text));
    }
    fs::remove_all(file.parent_path());
}

CM_TEST(dress_store, rename_and_delete) {
    DressStore s;
    s.set("A", "One", look());
    s.set("A", "Two", {});
    CHECK(!s.rename("A", "One", "Two"));
    CHECK(!s.rename("A", "None", "Three"));
    CHECK(!s.rename("A", "One", ""));
    CHECK(s.rename("A", "One", "Three"));
    CHECK(s.get("A", "Three") == look());
    CHECK(!s.get("A", "One"));
    CHECK(s.remove("A", "Three"));
    CHECK(!s.remove("A", "Three"));
    CHECK_EQ(s.names("A").size(), size_t(1));
}

CM_TEST(dress_store, an_infusion_is_kept_and_a_look_without_one_is_written_as_before) {
    const fs::path file = scratch("infusion") / "dress_looks.json";
    const auto text = [&] {
        std::ifstream f(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    std::string err;
    DressStore s;
    s.set("A", "Plain", look());
    CHECK(s.save(file, &err));
    CHECK(text().find("infusion") == std::string::npos);
    DressLook l = look();
    l.infusion = 79639;
    CHECK(!(l == look()));
    s.set("A", "Glow", l);
    DressLook only;
    CHECK(only.empty());
    only.infusion = 7;
    CHECK(!only.empty());
    only.infusion = 0;
    CHECK(!only.empty());
    s.set("A", "Off", only);
    CHECK(s.save(file, &err));
    DressStore back;
    CHECK(back.load(file, &err));
    CHECK_EQ(back.get("A", "Glow")->infusion.value_or(1), 79639u);
    CHECK_EQ(back.get("A", "Off")->infusion.value_or(1), 0u);   // the worn one is taken off
    CHECK(!back.get("A", "Plain")->infusion);
    // As an older Castlemist wrote it.
    std::ofstream(file, std::ios::binary) << R"({"version": 1, "looks": {"A": {"Old": {"slots": {"Coat": {"skin": 5}}}}}})";
    CHECK(back.load(file, &err));
    CHECK(!back.get("A", "Old")->infusion);
    std::ofstream(file, std::ios::binary) << R"({"version": 1, "looks": {"A": {"Bad": {"infusion": "x", "slots": {}}}}})";
    CHECK(!back.load(file, &err));
    fs::remove_all(file.parent_path());
}

CM_TEST(dress_store, a_guild_emblem_is_kept_and_a_look_without_one_is_written_as_before) {
    const fs::path file = scratch("emblem") / "dress_looks.json";
    const auto text = [&] {
        std::ifstream f(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    std::string err;
    DressStore s;
    s.set("A", "Plain", look());
    CHECK(s.save(file, &err));
    CHECK(text().find("guild_emblem") == std::string::npos);
    DressLook l = look(), off;
    l.emblem = GuildEmblem{2, 40, {473, 673, 71}, 4};
    CHECK(!(l == look()));
    off.emblem = GuildEmblem{};   // the guild's own one is taken off
    CHECK(!off.empty());
    s.set("A", "Guild", l);
    s.set("A", "Off", off);
    CHECK(s.save(file, &err));
    DressStore back;
    CHECK(back.load(file, &err));
    CHECK(back == s);
    CHECK(back.get("A", "Off")->emblem && !back.get("A", "Off")->emblem->any());
    CHECK(!back.get("A", "Plain")->emblem);
    fs::remove_all(file.parent_path());
}
