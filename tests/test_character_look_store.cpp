/// @file
/// @brief Tests for the per-character look presets file (look_store.h).

#include "test_framework.h"

#include "castlemist/character/look_store.h"
#include "castlemist/core/write_atomic.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace castlemist::character;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const char* test) {
    fs::path d = fs::temp_directory_path() / (std::string("cm_test_looks_") + test);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

} // namespace

CM_TEST(look_store, missing_file_loads_empty) {
    LookStore s;
    std::string err;
    CHECK(s.load(scratch("missing") / "character_looks.json", &err));
    CHECK(s.all().empty());
    CHECK(!s.get("Musa Blossom").has_value());
}

CM_TEST(look_store, round_trips_per_character) {
    fs::path f = scratch("roundtrip") / "character_looks.json";
    LookStore s;
    CharacterLook musa{3, 12, 1048, 2001, 0};
    musa.beard = 4;
    s.set("Musa Blossom", musa);
    s.set("Other", CharacterLook{1, 2, 3, 4, 5});
    std::string err;
    CHECK(s.save(f, &err));
    LookStore t;
    CHECK(t.load(f, &err));
    CHECK(t.get("Musa Blossom") == std::optional<CharacterLook>(musa));
    CHECK_EQ(t.get("Other")->hair_color2, 5u);
    CHECK(t.remove("Other"));
    CHECK(!t.get("Other").has_value());
}

CM_TEST(look_store, a_look_saved_before_beards_defaults_to_none) {
    fs::path f = scratch("legacy_beard") / "legacy.json";
    { std::ofstream o(f); o << R"({"looks":{"Synthetic":{"face":3,"hair":12}}})"; }
    LookStore s;
    std::string err;
    CHECK(s.load(f, &err));
    CHECK(s.get("Synthetic").has_value());
    CHECK_EQ(s.get("Synthetic")->beard, -1);
    CHECK_EQ(s.get("Synthetic")->hair, 12);
}

CM_TEST(look_store, malformed_file_is_rejected_and_keeps_the_store) {
    fs::path f = scratch("bad") / "character_looks.json";
    { std::ofstream o(f); o << "{\"looks\": [1, 2]}"; }
    LookStore s;
    s.set("Keep", CharacterLook{});
    std::string err;
    CHECK_FALSE(s.load(f, &err));
    CHECK(!err.empty());
    CHECK(s.get("Keep").has_value());
}

// T09b-F05: a failed save leaves the previous looks file whole (it used to be truncated first).
CM_TEST(look_store, failed_save_keeps_the_previous_file) {
    using castlemist::core::AtomicStep;
    fs::path d = scratch("failed_save");
    fs::path f = d / "character_looks.json";
    LookStore s;
    s.set("Synthetic One", CharacterLook{3, 12, 1048, 2001, 0});
    std::string err;
    CHECK(s.save(f, &err));
    std::ifstream in(f, std::ios::binary);
    const std::string before((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    s.set("Synthetic Two", CharacterLook{1, 2, 3, 4, 5});
    castlemist::core::set_write_atomic_fault_hook([](AtomicStep st, const std::string&) -> unsigned long {
        return st == AtomicStep::Write ? 112ul : 0ul;   // ERROR_DISK_FULL
    });
    const bool ok = s.save(f, &err);
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK_FALSE(ok);
    std::ifstream again(f, std::ios::binary);
    CHECK(std::string((std::istreambuf_iterator<char>(again)), std::istreambuf_iterator<char>()) == before);
    size_t entries = 0;
    for (const auto& e : fs::directory_iterator(d)) ++entries;
    CHECK_EQ(entries, size_t{1});
}
