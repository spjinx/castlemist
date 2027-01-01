/// @file
/// @brief addon.json: good, broken, unknown fields, wrong types, too large; which add-on fits which file.

#include "test_framework.h"

#include "castlemist/addon/manifest.h"
#include "castlemist/addon/folders.h"

#include <string>

namespace addon = castlemist::addon;

namespace {

/// Why @p json is refused; "" when it is not.
std::string why(const std::string& json) {
    std::string error;
    const auto m = addon::read_manifest(json, error);
    CHECK_EQ(m.has_value(), error.empty());
    return error;
}

/// A good addon.json with @p more in place of its last fields.
std::string with(const std::string& more) { return R"({"addon": 1, "name": "N", "for": ["MODL"], )" + more + "}"; }

} // namespace

CM_TEST(addon_manifest, a_good_one_is_read_whole) {
    std::string error;
    const auto m = addon::read_manifest(R"({"addon": 1, "name": "Größe", "version": "1.2", "author": "Somebody", "about": "Shows it.",
        "for": ["AMAT", "png", "DDS "], "run": "sub\\show.py", "with": "python", "args": ["--big", "a \"b\""], "seconds": 12,
        "colour": 3, "later": {}})", error);
    CHECK_EQ(error, std::string());
    CHECK(m.has_value());
    CHECK_EQ(m->name, std::string("Größe"));
    CHECK_EQ(m->version, std::string("1.2"));
    CHECK_EQ(m->program, std::string("sub/show.py"));
    CHECK_EQ(m->with, std::string("python"));
    CHECK_EQ(m->args.size(), size_t(2));
    CHECK_EQ(m->args[1], std::string("a \"b\""));
    CHECK_EQ(m->seconds, 12);
    // What this version does not know changes nothing, and is told.
    CHECK_EQ(m->unknown.size(), size_t(2));
    CHECK_EQ(m->unknown[0], std::string("colour"));
    CHECK_EQ(addon::files_text(*m), std::string("AMAT, png, DDS "));
}

CM_TEST(addon_manifest, the_least_there_must_be) {
    CHECK_EQ(why(with(R"("run": "a.exe")")), std::string());
    CHECK(why(R"({"addon": 1, "for": ["*"], "run": "a.exe"})").find("\"name\" is missing") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": "", "for": ["*"], "run": "a.exe"})").find("empty") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": "N", "run": "a.exe"})").find("\"for\" is missing") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": "N", "for": [], "run": "a.exe"})").find("empty") != std::string::npos);
    CHECK(why(with(R"("seconds": 3)")).find("\"run\" is missing") != std::string::npos);
    CHECK(why(with(R"("run": "a.py")")).find("\"with\" is missing") != std::string::npos);
    CHECK(!why(with(R"("run": "a.bat", "with": "cmd")")).empty());
    CHECK(!why(with(R"("run": "a.exe", "with": "python")")).empty());
}

CM_TEST(addon_manifest, broken_ones_say_why) {
    CHECK(!why("").empty());
    CHECK(!why("not json").empty());
    CHECK(!why("[1]").empty());
    CHECK(!why("{\"addon\": 1, \"name\": \"cut").empty());
    CHECK(why(std::string(60000, '[')).find("JSON") != std::string::npos);
    CHECK(why(R"({"name": "N", "for": ["*"], "run": "a.exe"})").find("\"addon\": 1") != std::string::npos);
    CHECK(why(R"({"addon": 2, "name": "N", "for": ["*"], "run": "a.exe"})").find("newer") != std::string::npos);
    CHECK(why(R"({"addon": "1", "name": "N", "for": ["*"], "run": "a.exe"})").find("\"addon\"") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": 5, "for": ["*"], "run": "a.exe"})").find("text") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": "N", "for": "MODL", "run": "a.exe"})").find("list") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": "N", "for": [7], "run": "a.exe"})").find("list") != std::string::npos);
    CHECK(why(R"({"addon": 1, "name": "N", "for": ["models"], "run": "a.exe"})").find("models") != std::string::npos);
    CHECK(!why(with(R"("run": "a.exe", "args": "x")")).empty());
    CHECK(!why(with(R"("run": "a.exe", "args": ["a\u0000b"])")).empty());
    for (const char* s : {"0", "301", "-1", "1.5", "\"9\""}) CHECK(why(with("\"run\": \"a.exe\", \"seconds\": " + std::string(s))).find("seconds") != std::string::npos);
    // A name that would read as another one, or break the line.
    CHECK(!why(R"({"addon": 1, "name": "a\nb", "for": ["*"], "run": "a.exe"})").empty());
    CHECK(!why(R"({"addon": 1, "name": "a\u202Eb", "for": ["*"], "run": "a.exe"})").empty());
    CHECK(!why(R"({"addon": 1, "name": ")" + std::string(61, 'n') + R"(", "for": ["*"], "run": "a.exe"})").empty());
}

CM_TEST(addon_manifest, too_large_is_not_read) {
    const std::string big = with("\"run\": \"a.exe\", \"x\": \"" + std::string(addon::kManifestLimit, 'x') + "\"");
    CHECK(why(big).find("too large") != std::string::npos);
}

CM_TEST(addon_manifest, the_program_lies_in_the_folder) {
    for (const char* good : {"a.exe", "sub/a.exe", "a b/c d.exe", "..a.exe", "COMMON.exe"}) CHECK(addon::stays_inside(good));
    for (const char* bad : {"", "..", "../a.exe", "..\\a.exe", "sub/../../a.exe", "/a.exe", "\\a.exe", "\\\\server\\a.exe", "C:\\a.exe", "C:a.exe",
                            "a.exe:other", "sub//a.exe", "a.exe.", "a.exe ", "NUL", "nul.exe", "sub/CON.exe", "COM1.exe", "a\tb.exe", "a*.exe"})
        CHECK_FALSE(addon::stays_inside(bad));
    CHECK(why(with(R"("run": "..\\other\\a.exe")")).find("own folder") != std::string::npos);
    CHECK(why(with(R"("run": "C:/Windows/System32/cmd.exe")")).find("own folder") != std::string::npos);
}

CM_TEST(addon_manifest, it_fits_by_code_or_type) {
    addon::Manifest m;
    m.files = {"MODL", "png"};
    CHECK(addon::fits(m, {"packfile", "MODL"}));
    CHECK(addon::fits(m, {"png", ".PNG"}));
    CHECK_FALSE(addon::fits(m, {"packfile", "AMAT"}));
    CHECK_FALSE(addon::fits(m, {"packfile", "modl"}));
    CHECK_FALSE(addon::fits(m, {"", ""}));
    m.files = {"*"};
    CHECK(addon::fits(m, {"binary", "...."}));
    CHECK_EQ(addon::files_text(m), std::string("every file"));
    m.files = {"packfile"};
    CHECK(addon::fits(m, {"packfile", "AMAT"}));

    // What the archive's files are, from their own bytes.
    const std::string pack("PF\5\0\0\0\14\0AMAT", 12);
    const auto facts = addon::facts_of({reinterpret_cast<const uint8_t*>(pack.data()), pack.size()});
    CHECK_EQ(facts.type, std::string("packfile"));
    CHECK_EQ(facts.code, std::string("AMAT"));
    const std::string text = "plain words of a text";
    CHECK_EQ(addon::facts_of({reinterpret_cast<const uint8_t*>(text.data()), text.size()}).type, std::string("text"));
    CHECK_EQ(addon::facts_of({}).code, std::string());
}

CM_TEST(addon_manifest, the_examples_are_good) {
    const std::filesystem::path examples = std::filesystem::path(CM_SOURCE_DIR) / "tools" / "addons";
    size_t n = 0;
    for (const auto& e : std::filesystem::directory_iterator(examples)) {
        if (!e.is_directory()) continue;
        const addon::Listed l = addon::look_at(e.path(), nullptr);
        CHECK_EQ(l.why, std::string());
        CHECK(l.state == addon::State::Off);
        CHECK(l.manifest && l.manifest->unknown.empty());
        ++n;
    }
    CHECK_EQ(n, size_t(2));
}
