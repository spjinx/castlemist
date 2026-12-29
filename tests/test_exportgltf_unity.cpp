/// @file
/// @brief Tests for exporting straight into a Unity project (exportgltf/unity_project.h):
///        the project check, safe folder names, the layout, path safety (no write
///        outside Assets/Castlemist_Exports, no traversal from a name, no link
///        followed, long paths refused) and the message after an export.

#include "test_framework.h"
#include "fs_sandbox.h"

#include "castlemist/exportgltf/unity_project.h"
#include "castlemist/exportgltf/vrchat_export.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <vector>
#include <algorithm>
#include <string>

#include "nlohmann/json.hpp"

using namespace castlemist::exportgltf;
namespace fs = std::filesystem;

namespace {

/// A folder shaped like a Unity project: Assets/ and ProjectSettings/.
fs::path make_project(const fs::path& at) {
    fs::create_directories(at / "Assets");
    fs::create_directories(at / "ProjectSettings");
    return at;
}

void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::string text_of(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

/// @p p lies inside @p root (lexically, after normalising).
bool inside(const fs::path& p, const fs::path& root) {
    const fs::path rel = p.lexically_normal().lexically_relative(root.lexically_normal());
    return !rel.empty() && *rel.begin() != "..";
}

/// A fresh folder with a short path under the system temp folder, removed again.
struct ShortDir {
    fs::path path;
    explicit ShortDir(const char* tag) {
        path = fs::temp_directory_path() / (std::string("cmu_") + tag + "_" + std::to_string(std::rand()));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~ShortDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

/// An export of @p t whose exporter wrote @p files (relative path -> text): claim, write, commit.
UnityCommit export_files(const UnityTarget& t, const std::map<std::string, std::string>& files) {
    const UnityClaim c = claim_unity_target(t);
    if (!c.ok) {
        UnityCommit r;
        r.why = c.why;
        return r;
    }
    for (const auto& [rel, text] : files) put(c.writeTo / fs::u8path(rel), text);
    return commit_unity_export(t, c);
}

bool has_item(const std::vector<std::string>& v, const std::string& item) {
    return std::find(v.begin(), v.end(), item) != v.end();
}

/// No staging folder is left in the project's exports folder.
bool no_stage_left(const fs::path& project) {
    const fs::path exports = project / "Assets" / "Castlemist_Exports";
    if (!fs::exists(exports)) return true;
    for (const auto& e : fs::directory_iterator(exports))
        if (e.path().filename().string().rfind(".c", 0) == 0) return false;
    return true;
}

#ifdef _WIN32
bool make_junction(const fs::path& link, const fs::path& target) {
    const std::string cmd = "cmd /c mklink /J \"" + link.string() + "\" \"" + target.string() + "\" >NUL 2>&1";
    return std::system(cmd.c_str()) == 0 && fs::exists(link);
}
#endif

} // namespace

CM_TEST(unity_export, project_check) {
    castlemist::test::FsSandbox sb("unity_export", "project_check");
    CHECK_FALSE(check_unity_project({}).ok);
    CHECK_FALSE(check_unity_project(sb.dir / "missing").ok);

    // Assets alone is not a project; ProjectSettings alone neither.
    fs::create_directories(sb.dir / "half" / "Assets");
    const UnityProjectCheck half = check_unity_project(sb.dir / "half");
    CHECK_FALSE(half.ok);
    CHECK(contains(half.why, "isn't a Unity project"));

    const fs::path p = make_project(sb.dir / "Proj");
    const UnityProjectCheck ok = check_unity_project(p);
    CHECK(ok.ok);
    CHECK(ok.root == fs::absolute(p).lexically_normal());
    // Picking the Assets folder itself means its project.
    const UnityProjectCheck assets = check_unity_project(p / "Assets");
    CHECK(assets.ok);
    CHECK(assets.root == ok.root);
    // A file is not a project.
    put(sb.dir / "file.txt", "x");
    CHECK_FALSE(check_unity_project(sb.dir / "file.txt").ok);
    CHECK(sb.intact());
}

CM_TEST(unity_export, folder_names) {
    CHECK_EQ(unity_folder_name("Iron Chest"), std::string("Iron Chest"));
    // Separators and traversal never survive: one plain name.
    CHECK_EQ(unity_folder_name("../../evil"), std::string("_.._evil"));
    CHECK_EQ(unity_folder_name("..\\..\\Windows"), std::string("_.._Windows"));
    CHECK_EQ(unity_folder_name("a/b\\c:d*e?f\"g<h>i|j"), std::string("a_b_c_d_e_f_g_h_i_j"));
    CHECK_EQ(unity_folder_name(".."), std::string("export"));
    CHECK_EQ(unity_folder_name(""), std::string("export"));
    CHECK_EQ(unity_folder_name("   "), std::string("export"));
    CHECK_EQ(unity_folder_name("C:"), std::string("C_"));
    // Names Unity skips: hidden, "~" at the end, cvs, .tmp.
    CHECK_EQ(unity_folder_name(".hidden"), std::string("hidden"));
    CHECK_EQ(unity_folder_name("backup~"), std::string("backup"));
    CHECK_EQ(unity_folder_name("CVS"), std::string("CVS_"));
    CHECK_EQ(unity_folder_name("thing.tmp"), std::string("thing_tmp"));
    // Windows devices.
    CHECK_EQ(unity_folder_name("con"), std::string("con_"));
    CHECK_EQ(unity_folder_name("LPT1"), std::string("LPT1_"));
    CHECK_EQ(unity_folder_name("CON.txt"), std::string("CON_.txt"));
    // Long names are cut at whole characters; UTF-8 is kept.
    const std::string longName(200, 'x');
    CHECK_EQ(unity_folder_name(longName).size(), kUnityNameMax);
    std::string accents;
    for (int i = 0; i < 70; ++i) accents += "\xC3\xA9";   // é, two bytes each
    const std::string cut = unity_folder_name(accents);
    CHECK_EQ(cut.size(), kUnityNameMax * 2);
    CHECK_EQ(unity_folder_name("Tr\xC3\xA9sor"), std::string("Tr\xC3\xA9sor"));
}

CM_TEST(unity_export, device_names_get_a_safe_stem) {
    // The "_" goes on the stem: "CON.txt_" would still open the CON device on Windows.
    CHECK_EQ(safe_file_name("CON.txt"), std::string("CON_.txt"));
    CHECK_EQ(safe_file_name("con.tar.gz"), std::string("con_.tar.gz"));
    CHECK_EQ(safe_file_name("Com1.png"), std::string("Com1_.png"));
    CHECK_EQ(safe_file_name("LPT9"), std::string("LPT9_"));
    CHECK_EQ(safe_file_name("nul"), std::string("nul_"));
    CHECK_EQ(safe_file_name("aux .txt"), std::string("aux_ .txt"));
    CHECK_EQ(safe_file_name("CONIN$"), std::string("CONIN$_"));
    CHECK_EQ(safe_file_name("conout$.log"), std::string("conout$_.log"));
    CHECK_EQ(safe_file_name("COM\xC2\xB9.txt"), std::string("COM\xC2\xB9_.txt"));   // COM + superscript one
    // Not devices: left alone.
    CHECK_EQ(safe_file_name("CONSOLE.txt"), std::string("CONSOLE.txt"));
    CHECK_EQ(safe_file_name("COM0"), std::string("COM0"));
    CHECK_EQ(safe_file_name("my.con"), std::string("my.con"));
    CHECK_EQ(safe_file_name("LPT10"), std::string("LPT10"));
}

CM_TEST(unity_export, layout_per_kind) {
    castlemist::test::FsSandbox sb("unity_export", "layout_per_kind");
    const fs::path p = make_project(sb.dir / "P");
    const UnityTarget m = plan_unity_export(p, UnityKind::Model, "model_12345", "model 12345");
    CHECK(m.ok);
    CHECK_EQ(m.assetsPath, std::string("Assets/Castlemist_Exports/Models/model_12345"));
    CHECK(m.folder == fs::absolute(p / "Assets" / "Castlemist_Exports" / "Models" / "model_12345").lexically_normal());
    CHECK_FALSE(m.exists);
    CHECK_EQ(plan_unity_export(p, UnityKind::Npc, "Logan_1", "npc 1").assetsPath,
             std::string("Assets/Castlemist_Exports/NPCs/Logan_1"));
    CHECK_EQ(plan_unity_export(p, UnityKind::Avatar, "My Char", "avatar My Char").assetsPath,
             std::string("Assets/Castlemist_Exports/Avatars/My Char"));
    // Worlds sit at the top, where Import World and the map tools look (map_<id>_*).
    CHECK_EQ(plan_unity_export(p, UnityKind::World, "map_1_World", "world 1").assetsPath,
             std::string("Assets/Castlemist_Exports/map_1_World"));
    // Planning writes nothing.
    CHECK_FALSE(fs::exists(p / "Assets" / "Castlemist_Exports"));
    // Not a project: not ok, with words for the user.
    const UnityTarget bad = plan_unity_export(sb.dir / "nope", UnityKind::Model, "x", "model 1");
    CHECK_FALSE(bad.ok);
    CHECK_FALSE(bad.why.empty());
    CHECK(sb.intact());
}

CM_TEST(unity_export, names_never_leave_the_exports_folder) {
    castlemist::test::FsSandbox sb("unity_export", "names_never_leave");
    // A short project path: the build tree's scratch folder can be deep enough (the gate's)
    // that these names pass kUnityPathMax there, which long_paths_are_refused covers.
    const ShortDir short_root("names");
    const fs::path p = make_project(short_root.path / "P");
    const fs::path exports = fs::absolute(p / "Assets" / "Castlemist_Exports").lexically_normal();
    for (const char* name : {"../../../outside", "..", ".", "/abs", "C:\\Windows\\System32", "\\\\server\\share",
                             "a/../../b", "Models/../../x", "con", "~", ".git"}) {
        for (UnityKind k : {UnityKind::Model, UnityKind::Npc, UnityKind::Avatar, UnityKind::World}) {
            const UnityTarget t = plan_unity_export(p, k, name, std::string("src ") + name);
            CHECK(t.ok);
            CHECK(inside(t.folder, exports));
            CHECK(t.folder.parent_path() == (k == UnityKind::World ? exports : exports / unity_kind_folder(k)));
            const UnityClaim c = claim_unity_target(t);
            CHECK(c.ok);
            if (k == UnityKind::World) {
                CHECK(c.stage.empty());
                CHECK(fs::is_directory(t.folder));   // a world's folder is claimed new, then written in place
                CHECK(c.writeTo == t.folder);
            } else {
                CHECK(inside(c.writeTo, exports));
                CHECK_FALSE(fs::exists(t.folder));   // nothing in the export folder before the commit
            }
            put(c.writeTo / "file.txt", "x");
            const UnityCommit done = commit_unity_export(t, c);
            CHECK(done.ok);
            CHECK(fs::is_regular_file(t.folder / kUnityMarker));
            CHECK(fs::is_regular_file(t.folder / "file.txt"));
        }
    }
    CHECK(no_stage_left(p));
    // Nothing was made beside Assets or above the project.
    size_t top = 0;
    for (const auto& e : fs::directory_iterator(p)) {
        (void)e;
        ++top;
    }
    CHECK_EQ(top, size_t(2));   // Assets, ProjectSettings
    size_t inAssets = 0;
    for (const auto& e : fs::directory_iterator(p / "Assets")) {
        (void)e;
        ++inAssets;
    }
    CHECK_EQ(inAssets, size_t(1));   // Castlemist_Exports
    CHECK(sb.intact());
}

CM_TEST(unity_export, locked_marker_rename_fails_even_when_temp_cleanup_succeeds) {
    ShortDir dir("locked_marker");
    const auto project = make_project(dir.path);
    auto plan = [&] { return plan_unity_export(project, UnityKind::Model, "box", "model 7"); };
    CHECK(export_files(plan(), {{"box.glb", "old"}}).ok);
    const auto t = plan();
    CHECK(t.exists);
    const auto marker = t.folder / kUnityMarker;
    const auto before = text_of(marker);
    // MinGW's open stream allows another reader, but denies delete/replace.
    std::ifstream lock(marker, std::ios::binary);
    CHECK(lock.is_open());
    const auto c = export_files(t, {{"box.glb", "new"}});
    CHECK_FALSE(c.ok);
    CHECK(contains(c.why, "marker"));
    CHECK_EQ(text_of(t.folder / "box.glb"), std::string("new"));
    CHECK_EQ(text_of(marker), before);
    CHECK_FALSE(fs::exists(t.folder / (std::string(kUnityMarker) + ".tmp")));
}

CM_TEST(unity_export, replace_updates_only_unchanged_files) {
    castlemist::test::FsSandbox sb("unity_export", "replace_unchanged");
    const fs::path p = make_project(sb.dir / "P");
    UnityTarget t = plan_unity_export(p, UnityKind::Model, "chest", "model 7");
    UnityCommit c = export_files(t, {{"chest.fbx", "fbx 1"}, {"materials.json", "mat 1"}, {"Textures/a.png", "a 1"}});
    CHECK(c.ok);
    CHECK_EQ(c.written.size(), size_t{3});
    const nlohmann::json marker = nlohmann::json::parse(text_of(t.folder / kUnityMarker));
    CHECK_EQ(marker.value("kind", ""), std::string("model"));
    CHECK_EQ(marker.value("source", ""), std::string("model 7"));
    CHECK_EQ(marker["files"].size(), size_t{3});
    CHECK_FALSE(marker["files"][0].value("sha1", "").empty());
    CHECK(has_item(unity_marker_files(t.folder), "Textures/a.png"));
    // Unity's files, the user's own, a user edit, and a user file where the export writes one.
    put(t.folder / "chest.fbx.meta", "guid: 1");
    put(t.folder / "MyPrefab.prefab", "user");
    put(t.folder / "materials.json", "my edit");
    put(t.folder / "Textures" / "b.png", "user b");

    t = plan_unity_export(p, UnityKind::Model, "chest", "model 7");
    CHECK(t.ok);
    CHECK(t.exists);
    CHECK_FALSE(t.renamed);
    c = export_files(t, {{"chest.fbx", "fbx 2"}, {"materials.json", "mat 2"}, {"Textures/a.png", "a 2"},
                         {"Textures/b.png", "b 2"}, {"new.json", "new"}});
    CHECK(c.ok);
    CHECK_EQ(text_of(t.folder / "chest.fbx"), std::string("fbx 2"));
    CHECK_EQ(text_of(t.folder / "Textures" / "a.png"), std::string("a 2"));
    CHECK_EQ(text_of(t.folder / "new.json"), std::string("new"));
    CHECK_EQ(text_of(t.folder / "materials.json"), std::string("my edit"));   // the user's edit stays
    CHECK_EQ(text_of(t.folder / "Textures" / "b.png"), std::string("user b"));
    CHECK_EQ(text_of(t.folder / "chest.fbx.meta"), std::string("guid: 1"));
    CHECK_EQ(text_of(t.folder / "MyPrefab.prefab"), std::string("user"));
    CHECK(has_item(c.kept, "materials.json"));
    CHECK(has_item(c.kept, "Textures/b.png"));
    CHECK_EQ(c.kept.size(), size_t{2});
    CHECK_FALSE(has_item(c.written, "materials.json"));
    // The user's edit is the user's now: a third export keeps it too.
    CHECK_FALSE(has_item(unity_marker_files(t.folder), "materials.json"));
    t = plan_unity_export(p, UnityKind::Model, "chest", "model 7");
    c = export_files(t, {{"materials.json", "mat 3"}});
    CHECK(has_item(c.kept, "materials.json"));
    CHECK_EQ(text_of(t.folder / "materials.json"), std::string("my edit"));
    // The message says what was kept.
    UnityExportSummary s;
    s.ok = true;
    s.fbx = true;
    s.assetsPath = t.assetsPath;
    unity_apply_commit(s, c);
    CHECK(contains(unity_export_message(s), "Castlemist kept yours: materials.json"));
    CHECK(no_stage_left(p));
    CHECK(sb.intact());
}

CM_TEST(unity_export, only_the_same_export_reuses_a_folder) {
    castlemist::test::FsSandbox sb("unity_export", "same_export");
    const fs::path p = make_project(sb.dir / "P");
    const UnityTarget first = plan_unity_export(p, UnityKind::Model, "chest", "model 7");
    CHECK(export_files(first, {{"chest.fbx", "fbx"}}).ok);
    // A copied marker makes no folder Castlemist's: another source of the same name gets a number.
    const fs::path mine = p / "Assets" / "Castlemist_Exports" / "Models" / "statue";
    put(mine / "notes.txt", "mine");
    fs::copy_file(first.folder / kUnityMarker, mine / kUnityMarker);
    const UnityTarget s = plan_unity_export(p, UnityKind::Model, "statue", "model 8");
    CHECK(s.ok);
    CHECK_FALSE(s.exists);
    CHECK(s.renamed);
    CHECK_EQ(s.name, std::string("statue_2"));
    // An older marker (format and kind only) neither.
    put(p / "Assets" / "Castlemist_Exports" / "Models" / "old" / kUnityMarker,
        R"({"format":"castlemist-unity-export","kind":"model","name":"old"})");
    CHECK_FALSE(plan_unity_export(p, UnityKind::Model, "old", "model 9").exists);
    // Another source under the same name: a new folder.
    const UnityTarget other = plan_unity_export(p, UnityKind::Model, "chest", "model 99");
    CHECK_FALSE(other.exists);
    CHECK_EQ(other.name, std::string("chest_2"));
    // Another kind's export of the same name is not "ours" for this kind.
    CHECK_FALSE(plan_unity_export(p, UnityKind::Avatar, "chest", "model 7").exists);
    // Even a marker copied with the same source only lets Castlemist update its listed, unchanged
    // files: the user's own stay.
    put(mine / "statue.fbx", "the user's");
    const UnityTarget again = plan_unity_export(p, UnityKind::Model, "statue", "model 7");
    CHECK(again.exists);
    const UnityCommit c = export_files(again, {{"statue.fbx", "ours"}});
    CHECK(c.ok);
    CHECK(has_item(c.kept, "statue.fbx"));
    CHECK_EQ(text_of(mine / "statue.fbx"), std::string("the user's"));
    CHECK_EQ(text_of(mine / "notes.txt"), std::string("mine"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, a_damaged_marker_is_not_castlemists) {
    castlemist::test::FsSandbox sb("unity_export", "bad_marker");
    const fs::path p = make_project(sb.dir / "P");
    const fs::path models = p / "Assets" / "Castlemist_Exports" / "Models";
    // Right keys, wrong types: reading them must not throw, and the folder is left alone.
    put(models / "a" / kUnityMarker,
        R"({"format":"castlemist-unity-export","version":"2","kind":"model","source":"model 1","name":"a"})");
    put(models / "b" / kUnityMarker,
        R"({"format":"castlemist-unity-export","version":2,"kind":1,"source":"model 2","name":"b"})");
    put(models / "c" / kUnityMarker,
        R"({"format":"castlemist-unity-export","version":2,"kind":"model","source":"model 3","name":"c",)"
        R"("files":[{"path":"c.fbx","size":"3","sha1":"x"}]})");
    put(models / "c" / "c.fbx", "the user's");
    const char* names[] = {"a", "b", "c"};
    const char* sources[] = {"model 1", "model 2", "model 3"};
    for (int i = 0; i < 3; ++i) {
        const UnityTarget t = plan_unity_export(p, UnityKind::Model, names[i], sources[i]);
        CHECK(t.ok);
        CHECK_FALSE(t.exists);
        CHECK(t.renamed);
    }
    CHECK(unity_marker_files(models / "c").empty());
    CHECK_EQ(text_of(models / "c" / "c.fbx"), std::string("the user's"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, a_folder_that_appears_after_the_plan_is_not_used) {
    castlemist::test::FsSandbox sb("unity_export", "appears_after_plan");
    const fs::path p = make_project(sb.dir / "P");
    const UnityTarget t = plan_unity_export(p, UnityKind::Npc, "guard", "npc 5");
    CHECK(t.ok);
    CHECK_FALSE(t.exists);
    const UnityClaim c = claim_unity_target(t);
    CHECK(c.ok);
    put(c.writeTo / "guard.glb", "glb");
    // Meanwhile, the user makes a folder of that name: it was not there when planned, so it is not used.
    put(t.folder / "mine.txt", "mine");
    const UnityCommit done = commit_unity_export(t, c);
    CHECK_FALSE(done.ok);
    CHECK(contains(done.why, "Something else"));
    CHECK_FALSE(fs::exists(t.folder / "guard.glb"));
    CHECK_FALSE(fs::exists(t.folder / kUnityMarker));
    CHECK_EQ(text_of(t.folder / "mine.txt"), std::string("mine"));
    CHECK(no_stage_left(p));
    // A world's folder is claimed new: one there already is refused.
    const UnityTarget w = plan_unity_export(p, UnityKind::World, "map_42_World", "world 42");
    put(w.folder / "GW2_42.unity", "scene");
    const UnityClaim wc = claim_unity_target(w);
    CHECK_FALSE(wc.ok);
    CHECK(contains(wc.why, "Something else"));
    CHECK_EQ(text_of(w.folder / "GW2_42.unity"), std::string("scene"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, a_failed_export_removes_only_what_it_made) {
    castlemist::test::FsSandbox sb("unity_export", "failed_export");
    const fs::path p = make_project(sb.dir / "P");
    // A first export that fails: no folder at all is left.
    const UnityTarget t = plan_unity_export(p, UnityKind::Model, "broken", "model 1");
    UnityClaim c = claim_unity_target(t);
    put(c.writeTo / "broken.glb", "half");
    abandon_unity_export(t, c);
    CHECK_FALSE(fs::exists(t.folder));
    CHECK(no_stage_left(p));
    // A failed replace (say the avatar's moves couldn't be made): the earlier export stays whole.
    const UnityTarget a = plan_unity_export(p, UnityKind::Avatar, "Hero", "avatar Hero");
    CHECK(export_files(a, {{"Hero.fbx", "old"}, {"Hero.animator.json", "old moves"}}).ok);
    const UnityTarget again = plan_unity_export(p, UnityKind::Avatar, "Hero", "avatar Hero");
    CHECK(again.exists);
    c = claim_unity_target(again);
    put(c.writeTo / "Hero.fbx", "new");
    abandon_unity_export(again, c);
    CHECK_EQ(text_of(a.folder / "Hero.fbx"), std::string("old"));
    CHECK_EQ(text_of(a.folder / "Hero.animator.json"), std::string("old moves"));
    CHECK(no_stage_left(p));
    // A world claimed new and failed: its folder goes; another world's stays.
    const UnityTarget w = plan_unity_export(p, UnityKind::World, "map_1_World", "world 1");
    c = claim_unity_target(w);
    CHECK(c.ok);
    put(w.folder / "cells" / "a.glb", "half");
    abandon_unity_export(w, c);
    CHECK_FALSE(fs::exists(w.folder));
    CHECK(fs::exists(a.folder / "Hero.fbx"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, a_failed_first_export_leaves_no_empty_folders) {
    castlemist::test::FsSandbox sb("unity_export", "no_empty_folders");
    const fs::path p = make_project(sb.dir / "P");
    const fs::path exports = p / "Assets" / "Castlemist_Exports";
    for (const UnityKind kind : {UnityKind::Model, UnityKind::World}) {
        const UnityTarget t = plan_unity_export(p, kind, "first", "source 1");
        const UnityClaim c = claim_unity_target(t);
        CHECK(c.ok);
        CHECK_EQ(c.made.size(), size_t(kind == UnityKind::World ? 1 : 2));   // Castlemist_Exports, and Models
        put(c.writeTo / "half.glb", "half");
        put(fs::path(c.made.back().path) += ".meta", "guid");   // Unity looked in meanwhile
        put(fs::path(c.made.front().path) += ".meta", "guid");
        if (kind == UnityKind::World) put(fs::path(t.folder) += ".meta", "guid");
        abandon_unity_export(t, c);
        CHECK_FALSE(fs::exists(exports));
        CHECK_FALSE(fs::exists(p / "Assets" / "Castlemist_Exports.meta"));
    }
    // The .meta files were there before the export (version control keeps no empty folder): they stay.
    for (const UnityKind kind : {UnityKind::Model, UnityKind::World}) {
        const fs::path meta = p / "Assets" / "Castlemist_Exports.meta";
        put(meta, "mine");
        const UnityTarget t = plan_unity_export(p, kind, "first", "source 1");
        const UnityClaim c = claim_unity_target(t);
        CHECK(c.ok);
        abandon_unity_export(t, c);
        CHECK_FALSE(fs::exists(exports));
        CHECK_EQ(text_of(meta), std::string("mine"));
        fs::remove(meta);
    }
    {
        const fs::path meta = exports / "first.meta";   // a world's own
        put(meta, "mine");
        const UnityTarget t = plan_unity_export(p, UnityKind::World, "first", "source 1");
        const UnityClaim c = claim_unity_target(t);
        CHECK(c.ok);
        CHECK_EQ(t.folder.filename().string(), std::string("first"));
        abandon_unity_export(t, c);
        CHECK_FALSE(fs::exists(t.folder));
        CHECK_EQ(text_of(meta), std::string("mine"));
        fs::remove_all(exports);
    }
    // A file of the user's in it, or a folder that was there before: they stay.
    const UnityTarget t = plan_unity_export(p, UnityKind::Model, "second", "source 2");
    UnityClaim c = claim_unity_target(t);
    put(exports / "notes.txt", "mine");
    abandon_unity_export(t, c);
    CHECK_EQ(text_of(exports / "notes.txt"), std::string("mine"));
    CHECK_FALSE(fs::exists(t.folder.parent_path()));
    fs::remove(exports / "notes.txt");
    c = claim_unity_target(t);
    CHECK_EQ(c.made.size(), size_t(1));
    abandon_unity_export(t, c);
    CHECK(fs::exists(exports));   // it was there, if empty
    CHECK(sb.intact());
}

CM_TEST(unity_export, blend_files_are_never_committed) {
    castlemist::test::FsSandbox sb("unity_export", "blend_files");
    const fs::path p = make_project(sb.dir / "P");
    const UnityTarget t = plan_unity_export(p, UnityKind::Avatar, "Hero", "avatar Hero");
    CHECK(export_files(t, {{"Hero.fbx", "fbx"}}).ok);
    put(t.folder / "Hero.blend", "the user's");
    put(t.folder / "Hero.blend1", "the user's backup");
    const UnityTarget again = plan_unity_export(p, UnityKind::Avatar, "Hero", "avatar Hero");
    const UnityCommit c = export_files(again, {{"Hero.fbx", "fbx 2"}, {"Hero.blend", "blender's"},
                                               {"Textures/x.blend1", "blender's"}});
    CHECK(c.ok);
    CHECK_EQ(text_of(t.folder / "Hero.blend"), std::string("the user's"));
    CHECK_EQ(text_of(t.folder / "Hero.blend1"), std::string("the user's backup"));
    CHECK_FALSE(fs::exists(t.folder / "Textures" / "x.blend1"));
    CHECK_FALSE(has_item(c.written, "Hero.blend"));
    CHECK_FALSE(has_item(c.kept, "Hero.blend"));
    CHECK_EQ(text_of(t.folder / "Hero.fbx"), std::string("fbx 2"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, worlds_are_never_written_over) {
    castlemist::test::FsSandbox sb("unity_export", "worlds_never_over");
    const fs::path p = make_project(sb.dir / "P");
    const UnityTarget w = plan_unity_export(p, UnityKind::World, "map_42_World", "world 42");
    const UnityClaim c = claim_unity_target(w);
    CHECK(c.ok);
    put(w.folder / "manifest.json", "{}");      // the world export's files...
    put(w.folder / "cells" / "c0.glb", "glb");
    const UnityCommit done = commit_unity_export(w, c);
    CHECK(done.ok);
    CHECK(has_item(done.written, "cells/c0.glb"));
    CHECK_EQ(unity_marker_source(w.folder), std::string("world 42"));
    put(w.folder / "GW2_42.unity", "scene");   // ...and Import World's scene
    const UnityTarget again = plan_unity_export(p, UnityKind::World, "map_42_World", "world 42");
    CHECK(again.ok);
    CHECK_FALSE(again.exists);
    CHECK(again.renamed);
    CHECK_EQ(again.name, std::string("map_42_World_2"));
    CHECK_EQ(again.assetsPath, std::string("Assets/Castlemist_Exports/map_42_World_2"));
    CHECK_EQ(text_of(w.folder / "GW2_42.unity"), std::string("scene"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, long_paths_are_refused) {
    castlemist::test::FsSandbox sb("unity_export", "long_paths");
    // A project deep enough that the export folder passes kUnityPathMax.
    fs::path deep = sb.dir;
    while (fs::absolute(deep).native().size() < kUnityPathMax - 30) deep /= "deeper_folder";
    const fs::path p = make_project(deep / "Proj");
    const UnityTarget t = plan_unity_export(p, UnityKind::Avatar, std::string(60, 'n'), "avatar n");
    CHECK_FALSE(t.ok);
    CHECK(contains(t.why, "too long"));
    CHECK_FALSE(claim_unity_target(t).ok);
    CHECK_FALSE(fs::exists(p / "Assets" / "Castlemist_Exports"));
    CHECK(sb.intact());
}

CM_TEST(unity_export, a_file_path_too_long_for_unity_is_refused) {
    castlemist::test::FsSandbox sb("unity_export", "long_file");
    const ShortDir short_root("lf");
    const fs::path p = make_project(short_root.path / "P");
    const UnityTarget t = plan_unity_export(p, UnityKind::Model, "chest", "model 1");
    CHECK(t.ok);
    const size_t room = kUnityFilePathMax - (t.folder.native().size() + 1 + std::string("Textures/").size());
    const UnityClaim c = claim_unity_target(t);
    put(c.writeTo / "chest.fbx", "fbx");
    // One file name one character too long for Unity: nothing is moved, no folder made.
    put(c.writeTo / "Textures" / (std::string(room - 3, 'x') + ".pn" + "g"), "png");
    const UnityCommit done = commit_unity_export(t, c);
    CHECK_FALSE(done.ok);
    CHECK(contains(done.why, "too long"));
    CHECK_FALSE(fs::exists(t.folder));
    CHECK(no_stage_left(p));
    // Just short enough: fine.
    const UnityClaim c2 = claim_unity_target(t);
    put(c2.writeTo / "Textures" / (std::string(room - 4, 'x') + ".png"), "png");
    CHECK(commit_unity_export(t, c2).ok);
    CHECK(sb.intact());
}

#ifdef _WIN32
CM_TEST(unity_export, links_are_never_followed) {
    castlemist::test::FsSandbox sb("unity_export", "links");
    const fs::path p = make_project(sb.dir / "P");
    const fs::path victim = sb.dir / "victim";
    put(victim / "keep.txt", "victim");
    fs::create_directories(p / "Assets" / "Castlemist_Exports");
    if (!make_junction(p / "Assets" / "Castlemist_Exports" / "Models", victim)) {
        std::printf("    skipped: cannot create a junction with mklink /J here\n");
        return;
    }
    // The kind's folder as a junction.
    const UnityTarget t = plan_unity_export(p, UnityKind::Model, "chest", "model 1");
    CHECK_FALSE(t.ok);
    CHECK(contains(t.why, "link"));
    CHECK_FALSE(claim_unity_target(t).ok);
    CHECK_FALSE(fs::exists(victim / "chest"));
    fs::remove(p / "Assets" / "Castlemist_Exports" / "Models");   // the junction only

    // The export folder itself as a junction, made after the plan: the claim checks again.
    const UnityTarget n = plan_unity_export(p, UnityKind::Npc, "guard", "npc 1");
    CHECK(n.ok);
    fs::create_directories(n.folder.parent_path());
    CHECK(make_junction(n.folder, victim));
    CHECK_FALSE(claim_unity_target(n).ok);
    CHECK_FALSE(fs::exists(victim / kUnityMarker));
    fs::remove(n.folder);

    // A child folder of a reused export (its Textures) as a junction: nothing is written there.
    const UnityTarget m = plan_unity_export(p, UnityKind::Model, "statue", "model 2");
    CHECK(export_files(m, {{"statue.fbx", "fbx"}, {"Textures/a.png", "a"}}).ok);
    fs::remove_all(m.folder / "Textures");
    CHECK(make_junction(m.folder / "Textures", victim));
    const UnityTarget again = plan_unity_export(p, UnityKind::Model, "statue", "model 2");
    CHECK(again.exists);
    const UnityCommit c = export_files(again, {{"statue.fbx", "fbx 2"}, {"Textures/a.png", "a 2"}});
    CHECK_FALSE(c.ok);
    CHECK(contains(c.why, "link"));
    CHECK_FALSE(fs::exists(victim / "a.png"));
    CHECK_EQ(text_of(m.folder / "statue.fbx"), std::string("fbx"));   // nothing moved at all
    fs::remove(m.folder / "Textures");
    CHECK(no_stage_left(p));

    // Assets itself as a junction: the plan refuses.
    const fs::path q = sb.dir / "Q";
    fs::create_directories(q / "ProjectSettings");
    const fs::path realAssets = sb.dir / "elsewhere";
    fs::create_directories(realAssets);
    CHECK(make_junction(q / "Assets", realAssets));
    const UnityTarget viaLink = plan_unity_export(q, UnityKind::Model, "chest", "model 1");
    CHECK_FALSE(viaLink.ok);
    CHECK(contains(viaLink.why, "link"));
    CHECK_FALSE(fs::exists(realAssets / "Castlemist_Exports"));
    fs::remove(q / "Assets");
    CHECK_EQ(text_of(victim / "keep.txt"), std::string("victim"));
    CHECK(sb.intact());
}
#endif

CM_TEST(unity_export, message_says_what_where_and_next) {
    UnityExportSummary s;
    s.kind = UnityKind::Model;
    s.ok = true;
    s.assetsPath = "Assets/Castlemist_Exports/Models/chest";
    s.written = {"chest.fbx", "chest.fbx.meta", "materials.json", "Textures/Gold - BaseColor.png",
                 "Textures/Gold - Normal.png", "blender.log", kUnityMarker};
    s.fbx = true;
    CHECK_EQ(unity_files_listing(s.written), std::string("chest.fbx, materials.json, Textures/ (2 files)"));
    std::string m = unity_export_message(s);
    CHECK(contains(m, "Assets/Castlemist_Exports/Models/chest"));
    CHECK(contains(m, "Wrote: chest.fbx, materials.json, Textures/ (2 files)"));
    CHECK(contains(m, "Switch to Unity; it imports by itself."));
    CHECK_FALSE(contains(m, "Missing"));
    CHECK_FALSE(contains(m, ".meta"));
    CHECK_FALSE(contains(m, "kept"));

    // Missing textures from the export's issues, with their reason in plain words; a cap on the list.
    std::vector<TextureIssue> issues;
    for (uint32_t i = 0; i < 6; ++i)
        issues.push_back({7004, 0u, "Gold", 9000 + i, "Normal " + std::to_string(i),
                          castlemist::extract::MissingTextureReason::NotInDat});
    issues.push_back({7004, std::nullopt, "", 9999, "Diffuse", castlemist::extract::MissingTextureReason::WriteFailed});
    unity_add_texture_issues(s, issues);
    s.fbx = false;
    s.fbxWhy = "Blender wasn't found";
    m = unity_export_message(s);
    CHECK(contains(m, "Missing textures: 7"));
    CHECK(contains(m, "- Gold - Normal 0: it isn't in your Gw2.dat"));
    CHECK(contains(m, "- and 2 more"));
    CHECK(contains(m, "No .fbx: Blender wasn't found. Unity needs the .fbx. Install Blender 4.x"));
    CHECK(has_item(s.missingTextures, "Model 7004 - Diffuse: Castlemist couldn't save it (try a shorter project path)"));
    CHECK_EQ(std::string(unity_missing_reason_name(castlemist::extract::MissingTextureReason::DecodeFailed)),
             std::string("DecodeFailed"));

    // A world that Blender converted only in part: the real count, not "No .fbx".
    s.missingTextures.clear();
    s.kind = UnityKind::World;
    s.fbxCount = 12;
    s.fbxWhy = "Blender failed (its log is in the folder)";
    m = unity_export_message(s);
    CHECK(contains(m, "Only 12 .fbx files were made: Blender failed (its log is in the folder)."));
    CHECK_FALSE(contains(m, "No .fbx"));
    CHECK_FALSE(contains(m, "Install Blender"));
    s.fbxCount = 0;

    // What to do next, by kind.
    s.kind = UnityKind::Avatar;
    s.animator = false;
    s.animatorWhy = "no animation machine for this race";
    m = unity_export_message(s);
    CHECK(contains(m, "Import Humanoid from Manifest"));
    CHECK(contains(m, "No GW2 moves: no animation machine for this race"));
    s.kind = UnityKind::World;
    s.renamed = true;
    m = unity_export_message(s);
    CHECK(contains(m, "Import World"));
    CHECK(contains(m, "new name"));
    s.kind = UnityKind::Npc;
    CHECK(contains(unity_export_message(s), "Import NPC Model Folder"));

    UnityExportSummary failed;
    failed.ok = false;
    failed.error = "The NPC has no body to export.";
    failed.assetsPath = "Assets/Castlemist_Exports/NPCs/x";
    m = unity_export_message(failed);
    CHECK(contains(m, "didn't finish"));
    CHECK(contains(m, "no body"));
    CHECK_FALSE(contains(m, "Switch to Unity"));
    // A failed commit fails the summary with its reason.
    UnityExportSummary ok;
    ok.ok = true;
    UnityCommit bad;
    bad.why = "Something else is now in X. Export again.";
    unity_apply_commit(ok, bad);
    CHECK_FALSE(ok.ok);
    CHECK_EQ(ok.error, bad.why);
}
