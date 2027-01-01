/// @file
/// @brief The add-on folder: the list, the switch and its fingerprint, and deleting without following links.

#include "addon_fixture.h"
#include "test_framework.h"

#include <fstream>

namespace addon = castlemist::addon;
namespace fs = std::filesystem;
using castlemist::test::AddonFolder;

namespace {
constexpr char kGood[] = R"({"addon": 1, "name": "Good", "for": ["*"], "run": "a.py", "with": "python"})";
}

CM_TEST(addon_folders, every_folder_is_a_line) {
    const AddonFolder f;
    const fs::path root = f.dir / "addons";
    addon::Switches none(f.dir / "addons.json");
    CHECK(addon::list_addons(root, none).empty());   // it need not be there
    f.write("addons/b good/addon.json", kGood);
    f.write("addons/b good/a.py", "print()");
    f.write("addons/a broken/addon.json", "{");
    f.write("addons/c empty/readme.txt", "x");
    f.write("addons/d no program/addon.json", kGood);
    f.write("addons/a file.txt", "x");
    const auto all = addon::list_addons(root, none);
    CHECK_EQ(all.size(), size_t(4));
    CHECK_EQ(all[0].id, std::string("a broken"));
    CHECK(all[0].state == addon::State::Broken && all[0].why.find("JSON") != std::string::npos);
    CHECK(all[1].state == addon::State::Off && all[1].why.empty() && all[1].manifest->name == "Good");
    CHECK(all[2].state == addon::State::Broken && all[2].why.find("no addon.json") != std::string::npos);
    CHECK(all[3].state == addon::State::Broken && all[3].why.find("program is not there") != std::string::npos);
}

CM_TEST(addon_folders, on_until_a_file_changes) {
    const AddonFolder f;
    f.write("addons/x/addon.json", kGood);
    f.write("addons/x/a.py", "import helper");
    f.write("addons/x/lib/helper.py", "1");
    const fs::path root = f.dir / "addons", file = f.dir / "settings" / "addons.json";
    const auto state = [&] { return addon::list_addons(root, addon::Switches(file)).at(0); };
    CHECK(state().state == addon::State::Off);

    std::string error;
    const std::string print = addon::fingerprint(root / "x", error);
    CHECK_EQ(error, std::string());
    CHECK_EQ(print.size(), size_t(64));
    addon::Switches s(file);
    CHECK(s.set("x", print, error));
    CHECK(state().state == addon::State::On);   // read back from the disk

    // Any file of it, not only the program: the program loads the others.
    f.write("addons/x/lib/helper.py", "2");
    CHECK(state().state == addon::State::Changed);
    CHECK(state().why.find("off again") != std::string::npos);
    f.write("addons/x/lib/helper.py", "1");
    CHECK(state().state == addon::State::On);
    f.write("addons/x/new.py", "");
    CHECK(state().state == addon::State::Changed);
    fs::remove(root / "x" / "new.py");
    fs::rename(root / "x" / "lib" / "helper.py", root / "x" / "lib" / "helped.py");
    CHECK(state().state == addon::State::Changed);
    fs::rename(root / "x" / "lib" / "helped.py", root / "x" / "lib" / "helper.py");
    f.write("addons/x/addon.json", std::string(kGood) + " ");
    CHECK(state().state == addon::State::Changed);

    CHECK(s.set("x", "", error));
    CHECK(state().state == addon::State::Off);
}

CM_TEST(addon_folders, a_broken_switch_file_means_off) {
    const AddonFolder f;
    f.write("addons/x/addon.json", kGood);
    f.write("addons/x/a.py", "");
    for (const char* text : {"", "{", "[]", R"({"on": 5})", R"({"on": {"x": true}})", R"({"on": {"x": "short"}})"}) {
        f.write("addons.json", text);
        CHECK(addon::list_addons(f.dir / "addons", addon::Switches(f.dir / "addons.json")).at(0).state == addon::State::Off);
    }
}

CM_TEST(addon_folders, a_copy_has_the_same_fingerprint) {
    const AddonFolder f;
    f.write("x/addon.json", kGood);
    f.write("x/a.py", "print()");
    f.write("x/deep/er/data.bin", std::string("\0\1\2", 3));
    std::string error;
    const std::string print = addon::fingerprint(f.dir / "x", error, f.dir / "copy");
    CHECK_EQ(error, std::string());
    CHECK_EQ(addon::fingerprint(f.dir / "copy", error), print);
    CHECK_EQ(AddonFolder::read(f.dir / "copy" / "deep" / "er" / "data.bin"), std::string("\0\1\2", 3));
    CHECK_EQ(addon::fingerprint(f.dir / "x", error, f.dir / "copy"), std::string());   // never into a folder that is there
    CHECK_FALSE(error.empty());
    CHECK_EQ(addon::fingerprint(f.dir / "nothing", error), std::string());
}

CM_TEST(addon_folders, a_link_is_no_add_on) {
    const AddonFolder f;
    f.write("real/addon.json", kGood);
    f.write("real/a.py", "");
    f.write("addons/x/addon.json", kGood);
    f.write("addons/x/a.py", "");
    CHECK(make_junction_to(f.dir / "addons" / "x" / "more", f.dir / "real"));
    CHECK(make_junction_to(f.dir / "addons" / "y", f.dir / "real"));
    std::string error;
    CHECK_EQ(addon::fingerprint(f.dir / "addons" / "x", error), std::string());
    CHECK(error.find("link") != std::string::npos);
    const addon::Listed y = addon::look_at(f.dir / "addons" / "y", nullptr);
    CHECK(y.state == addon::State::Broken && y.why.find("link") != std::string::npos);
}

CM_TEST(addon_folders, deleting_takes_the_link_and_leaves_what_it_points_at) {
    const AddonFolder f;
    f.write("keep/precious.txt", "keep me");
    f.write("gone/a/b/c.txt", "x");
    CHECK(make_junction_to(f.dir / "gone" / "a" / "link", f.dir / "keep"));
    SetFileAttributesW((f.dir / "gone" / "a" / "b" / "c.txt").c_str(), FILE_ATTRIBUTE_READONLY);
    const auto size = addon::tree_size(f.dir / "gone", 1000);
    CHECK_EQ(size.bytes, uint64_t(1));
    CHECK(addon::remove_tree(f.dir / "gone"));
    CHECK_FALSE(fs::exists(f.dir / "gone"));
    CHECK_EQ(AddonFolder::read(f.dir / "keep" / "precious.txt"), std::string("keep me"));
    // The folder itself is a link.
    CHECK(make_junction_to(f.dir / "gone", f.dir / "keep"));
    CHECK(addon::remove_tree(f.dir / "gone"));
    CHECK_EQ(AddonFolder::read(f.dir / "keep" / "precious.txt"), std::string("keep me"));
    CHECK(addon::remove_tree(f.dir / "never there"));
}
