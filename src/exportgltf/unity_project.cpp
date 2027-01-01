/// @file
/// @brief Export straight into a user's Unity project (castlemist/exportgltf/unity_project.h).

#include "castlemist/exportgltf/unity_project.h"

#include "castlemist/exportgltf/vrchat_export.h"   // safe_file_name
#include "long_path.h"
#include "sha1.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <system_error>

#include "nlohmann/json.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace castlemist::exportgltf {
namespace {

namespace fs = std::filesystem;

constexpr const char* kMarkerFormat = "castlemist-unity-export";

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

fs::path from_utf8(std::string_view s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool is_dir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

/// The first @p max whole UTF-8 characters of @p s.
std::string cap_chars(const std::string& s, size_t max) {
    size_t chars = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) continue;   // a continuation byte
        if (chars == max) return s.substr(0, i);
        ++chars;
    }
    return s;
}

constexpr int kMarkerVersion = 2;
/// The staging folders: Castlemist_Exports/.c<n>, n 1..99, at most 4 characters, so a staged
/// file's path is never longer than its final one (Models, NPCs, Avatars are 4 or more).
constexpr const char* kStagePrefix = ".c";

/// One file a marker lists.
struct LedgerEntry {
    uint64_t size = 0;
    std::string sha1;   ///< empty for a world's files (never rewritten, so never compared)
};
using Ledger = std::map<std::string, LedgerEntry>;   ///< by relative path, '/' separated

/// Every field the marker readers use has the type they expect, so their value() calls can't throw.
/// A hand-edited or damaged marker fails this and counts as not Castlemist's.
bool marker_shape_ok(const nlohmann::json& j) {
    if (!j.is_object()) return false;
    const auto typed = [&](const nlohmann::json& o, const char* key, bool (nlohmann::json::*is)() const noexcept) {
        return !o.contains(key) || (o[key].*is)();
    };
    if (!typed(j, "format", &nlohmann::json::is_string) || !typed(j, "version", &nlohmann::json::is_number_integer) ||
        !typed(j, "kind", &nlohmann::json::is_string) || !typed(j, "source", &nlohmann::json::is_string) ||
        !typed(j, "name", &nlohmann::json::is_string) || !typed(j, "files", &nlohmann::json::is_array))
        return false;
    if (j.contains("files"))
        for (const nlohmann::json& e : j["files"])
            if (!e.is_object() || !typed(e, "path", &nlohmann::json::is_string) ||
                !typed(e, "size", &nlohmann::json::is_number_unsigned) || !typed(e, "sha1", &nlohmann::json::is_string))
                return false;
    return true;
}

/// The marker of @p dir, or null when there is none or it is not Castlemist's.
nlohmann::json read_marker(const fs::path& dir) {
    std::ifstream f(long_path(dir / kUnityMarker), std::ios::binary);
    if (!f) return nullptr;
    try {
        nlohmann::json j;
        f >> j;
        if (marker_shape_ok(j) && j.value("format", "") == kMarkerFormat) return j;
    } catch (...) {
    }
    return nullptr;
}

/// The marker of folder @p dir names Castlemist's export of @p kind from @p source.
bool marker_is(const fs::path& dir, UnityKind kind, std::string_view source) {
    const nlohmann::json j = read_marker(dir);
    return !j.is_null() && j.value("version", 0) >= kMarkerVersion && j.value("kind", "") == unity_kind_name(kind) &&
           !source.empty() && j.value("source", "") == source;
}

Ledger marker_ledger(const nlohmann::json& j) {
    Ledger out;
    if (j.is_null() || !j.contains("files") || !j["files"].is_array()) return out;
    for (const nlohmann::json& e : j["files"]) {
        if (!e.is_object() || !e.contains("path") || !e["path"].is_string()) continue;
        LedgerEntry le;
        le.size = e.value("size", uint64_t{0});
        le.sha1 = e.value("sha1", "");
        out[e["path"].get<std::string>()] = le;
    }
    return out;
}

/// Writes @p dir's marker through a temporary file and a rename.
bool write_marker(const fs::path& dir, const UnityTarget& t, const Ledger& files) {
    nlohmann::json list = nlohmann::json::array();
    for (const auto& [path, e] : files) {
        nlohmann::json item{{"path", path}, {"size", e.size}};
        if (!e.sha1.empty()) item["sha1"] = e.sha1;
        list.push_back(std::move(item));
    }
    const nlohmann::json marker{{"format", kMarkerFormat}, {"version", kMarkerVersion},
                                {"kind", unity_kind_name(t.kind)}, {"source", t.source},
                                {"name", t.name},          {"files", std::move(list)}};
    const fs::path tmp = dir / (std::string(kUnityMarker) + ".tmp");
    {
        std::ofstream f(long_path(tmp), std::ios::binary | std::ios::trunc);
        f << marker.dump(1) << "\n";
        f.close();
        if (!f) {
            std::error_code ignored;
            fs::remove(long_path(tmp), ignored);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(long_path(tmp), long_path(dir / kUnityMarker), ec);
    if (!ec) return true;
    fs::remove(long_path(tmp), ec);
    return false;
}

/// The SHA-1 of file @p p's bytes, or "" when it cannot be read.
std::string file_sha1(const fs::path& p) {
    std::ifstream f(long_path(p), std::ios::binary);
    if (!f) return {};
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (f.bad()) return {};
    return sha1_hex(bytes);
}

/// Is @p p a real folder (or, with @p may_be_missing, nothing yet)? Plain @p why when not.
bool real_folder(const fs::path& p, bool may_be_missing, std::string& why) {
    std::error_code ec;
    switch (entry_kind(p, ec)) {
    case EntryKind::Directory: return true;
    case EntryKind::None:
        if (may_be_missing) return true;
        why = "The folder " + utf8(p) + " is gone. Export again.";
        return false;
    case EntryKind::Link:
        why = "The folder " + utf8(p) + " is a link to somewhere else, so Castlemist won't write there.";
        return false;
    case EntryKind::File:
        why = "There is a file where Castlemist needs a folder: " + utf8(p) + ".";
        return false;
    case EntryKind::Error: break;
    }
    why = "Castlemist can't read " + utf8(p) + ": " + ec.message();
    return false;
}

/// Every folder from the project's Assets down to @p folder is a real folder, not a
/// link (one that is not there yet is fine with @p may_be_missing). Plain @p why when not.
bool no_links_down(const fs::path& project, const fs::path& folder, bool may_be_missing, std::string& why) {
    const fs::path rel = folder.lexically_normal().lexically_relative(project.lexically_normal());
    if (rel.empty() || *rel.begin() != "Assets") {
        why = "The export folder isn't inside " + std::string(kUnityExportsDir) + ".";
        return false;
    }
    fs::path cur = project;
    for (const fs::path& part : rel) {
        if (part == ".." || part == ".") {
            why = "The export folder isn't inside " + std::string(kUnityExportsDir) + ".";
            return false;
        }
        cur /= part;
        if (!real_folder(cur, may_be_missing, why)) return false;
    }
    return true;
}

/// The .meta file Unity keeps beside @p folder.
fs::path meta_of(fs::path folder) {
    folder += ".meta";
    return folder;
}

bool has_meta(const fs::path& folder) {
    std::error_code ec;
    return entry_kind(meta_of(folder), ec) != EntryKind::None;
}

void remove_meta(const fs::path& folder) {
    std::error_code ec;
    if (entry_kind(meta_of(folder), ec) == EntryKind::File) fs::remove(long_path(meta_of(folder)), ec);
}

/// Makes @p rel's folders below @p base one at a time, each checked: no link, no file. @p made
/// gets those that were not there.
bool make_checked_dirs(const fs::path& base, const fs::path& rel, std::string& why,
                       std::vector<UnityMadeFolder>* made = nullptr) {
    fs::path cur = base;
    for (const fs::path& part : rel) {
        cur /= part;
        if (!real_folder(cur, true, why)) return false;
        std::error_code ec;
        if (entry_kind(cur, ec) == EntryKind::None) {
            const bool hadMeta = has_meta(cur);
            const bool created = fs::create_directory(long_path(cur), ec);
            if (created && made) made->push_back({cur, hadMeta});
            if (ec) {
                why = "Castlemist can't make the folder " + utf8(cur) + ": " + ec.message();
                return false;
            }
            if (!real_folder(cur, false, why)) return false;
        }
    }
    return true;
}

/// Removes the folders a claim made that are empty, the inner one first. Unity may have given one
/// its .meta file meanwhile: that goes with its folder, but not one that was there before.
void remove_made(const std::vector<UnityMadeFolder>& made) {
    for (auto it = made.rbegin(); it != made.rend(); ++it) {
        std::error_code ec;
        if (entry_kind(it->path, ec) != EntryKind::Directory || !fs::remove(long_path(it->path), ec)) return;   // not empty: it stays
        if (!it->hadMeta) remove_meta(it->path);
    }
}

/// Moves @p from over or onto @p to (same volume).
bool move_file(const fs::path& from, const fs::path& to, std::string& why) {
#ifdef _WIN32
    if (MoveFileExW(long_path(from).c_str(), long_path(to).c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    why = "Castlemist couldn't write " + utf8(to) + " (error " + std::to_string(GetLastError()) + ").";
    return false;
#else
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return true;
    why = "Castlemist couldn't write " + utf8(to) + ": " + ec.message();
    return false;
#endif
}

bool ends_with_ci(const std::string& s, const char* end) {
    const size_t n = std::char_traits<char>::length(end);
    return s.size() >= n && lower_ascii(s.substr(s.size() - n)) == end;
}

/// The files under @p dir, relative and '/' separated, with their sizes.
bool list_tree(const fs::path& dir, std::vector<std::pair<std::string, uint64_t>>& out, std::string& why) {
    const std::string base = utf8(long_path(dir, true));
    std::error_code ec;
    const bool ok = walk_files(dir, ec, [&](const fs::path& p, uint64_t size) {
        std::string s = utf8(p);
        if (s.size() <= base.size() + 1 || s.compare(0, base.size(), base) != 0) return;
        s = s.substr(base.size() + 1);
        std::replace(s.begin(), s.end(), '\\', '/');
        out.emplace_back(std::move(s), size);
    });
    if (!ok) why = "Castlemist can't read " + utf8(dir) + ": " + ec.message();
    std::sort(out.begin(), out.end());
    return ok;
}

/// @p folder is exactly one level below @p parent (no "..", no separator).
bool one_level_below(const fs::path& parent, const fs::path& folder) {
    const fs::path rel = folder.lexically_normal().lexically_relative(parent.lexically_normal());
    return !rel.empty() && std::distance(rel.begin(), rel.end()) == 1 && rel != ".." && rel != ".";
}

} // namespace

const char* unity_kind_name(UnityKind kind) {
    switch (kind) {
    case UnityKind::Model: return "model";
    case UnityKind::Npc: return "npc";
    case UnityKind::Avatar: return "avatar";
    case UnityKind::World: return "world";
    }
    return "model";
}

const char* unity_kind_folder(UnityKind kind) {
    switch (kind) {
    case UnityKind::Model: return "Models";
    case UnityKind::Npc: return "NPCs";
    case UnityKind::Avatar: return "Avatars";
    case UnityKind::World: return "";
    }
    return "Models";
}

UnityProjectCheck check_unity_project(const fs::path& dir) {
    UnityProjectCheck r;
    if (dir.empty()) {
        r.why = "Pick your Unity project's folder.";
        return r;
    }
    std::error_code ec;
    fs::path root = fs::absolute(dir, ec).lexically_normal();
    if (ec) root = dir.lexically_normal();
    if (root.has_relative_path() && !root.has_filename()) root = root.parent_path();   // a trailing separator
    // The Assets folder itself: a common pick. Its project is the folder above.
    if (lower_ascii(utf8(root.filename())) == "assets" && is_dir(root.parent_path() / "ProjectSettings"))
        root = root.parent_path();
    if (!is_dir(root)) {
        r.why = "That folder doesn't exist: " + utf8(root);
        return r;
    }
    if (!is_dir(root / "Assets") || !is_dir(root / "ProjectSettings")) {
        r.why = "That folder isn't a Unity project. A Unity project has an Assets folder and a ProjectSettings "
                "folder. Pick the folder that holds both.";
        return r;
    }
    r.ok = true;
    r.root = root;
    return r;
}

std::string unity_folder_name(std::string_view raw) {
    std::string s = safe_file_name(std::string(raw));
    for (int round = 0; round < 4; ++round) {   // each fix may uncover another; a few rounds settle it
        const std::string before = s;
        while (!s.empty() && s.back() == '~') s.pop_back();   // Unity skips "name~"
        while (!s.empty() && s.front() == '.') s.erase(s.begin());   // Unity skips ".name"
        if (lower_ascii(s) == "cvs") s += "_";
        if (s.size() >= 4 && lower_ascii(s.substr(s.size() - 4)) == ".tmp") s[s.size() - 4] = '_';
        s = cap_chars(s, kUnityNameMax);
        s = s.empty() ? std::string() : safe_file_name(s);
        if (s == before) break;
    }
    if (s.empty() || s == "_") return "export";
    return s;
}

UnityTarget plan_unity_export(const fs::path& project, UnityKind kind, std::string_view name, std::string_view source) {
    UnityTarget t;
    t.kind = kind;
    t.source = std::string(source);
    const UnityProjectCheck pc = check_unity_project(project);
    if (!pc.ok) {
        t.why = pc.why;
        return t;
    }
    t.project = pc.root;
    const fs::path exports = pc.root / "Assets" / "Castlemist_Exports";
    const std::string sub = unity_kind_folder(kind);
    const fs::path parent = sub.empty() ? exports : exports / sub;
    const std::string base = unity_folder_name(name);

    // A free name, or Castlemist's own export of the same thing (written over, file by file).
    // A world is never written over; anything else that holds the name is left alone.
    std::string chosen;
    for (int n = 1; n <= 99 && chosen.empty(); ++n) {
        const std::string candidate =
            n == 1 ? base : unity_folder_name(cap_chars(base, kUnityNameMax - 3) + "_" + std::to_string(n));
        const fs::path f = parent / from_utf8(candidate);
        std::error_code ec;
        const EntryKind k = entry_kind(f, ec);
        if (k == EntryKind::None) {
            chosen = candidate;
        } else if (k == EntryKind::Directory && kind != UnityKind::World && marker_is(f, kind, source)) {
            chosen = candidate;
            t.exists = true;
        }
        t.renamed = !chosen.empty() && n > 1;
    }
    if (chosen.empty()) {
        t.why = "Every name for " + base + " is taken in " + utf8(parent) + ". Delete some old exports in Unity.";
        return t;
    }
    t.name = chosen;
    t.folder = parent / from_utf8(chosen);
    t.assetsPath = std::string(kUnityExportsDir) + "/" + (sub.empty() ? std::string() : sub + "/") + chosen;
    if (!one_level_below(parent, t.folder)) {   // the name is one plain folder name; this cannot fail, checked anyway
        t.why = "Castlemist can't use the name " + std::string(name) + ".";
        return t;
    }
    if (t.folder.native().size() > kUnityPathMax) {
        t.why = "Your Unity project's folder path is too long for exports. Move the project to a shorter path, "
                "like C:\\Unity\\" + utf8(pc.root.filename()) + ", and pick it again.";
        return t;
    }
    if (!no_links_down(t.project, t.folder, true, t.why)) return t;
    t.ok = true;
    return t;
}

namespace {

std::string too_long(const UnityTarget& t, size_t chars) {
    return "Your Unity project's folder path is too long for this export: one file's path would be " +
           std::to_string(chars) + " characters, and Unity stops at 260. Move the project to a shorter path, like "
           "C:\\Unity\\" + utf8(t.project.filename()) + ", and pick it again.";
}

/// The kind's folder (or Castlemist_Exports for a world).
fs::path parent_of(const UnityTarget& t) {
    const fs::path exports = t.project / "Assets" / "Castlemist_Exports";
    const std::string sub = unity_kind_folder(t.kind);
    return sub.empty() ? exports : exports / sub;
}

UnityCommit commit_world(const UnityTarget& t) {
    UnityCommit c;
    if (!no_links_down(t.project, t.folder, false, c.why)) return c;
    std::vector<std::pair<std::string, uint64_t>> files;
    if (!list_tree(t.folder, files, c.why)) return c;
    Ledger ledger;
    for (const auto& [rel, size] : files) {
        if (rel == kUnityMarker) continue;
        ledger[rel].size = size;
        c.written.push_back(rel);
    }
    if (!write_marker(t.folder, t, ledger)) {
        c.why = "Castlemist can't write in " + utf8(t.folder) + ".";
        return c;
    }
    c.ok = true;
    return c;
}

} // namespace

UnityClaim claim_unity_target(const UnityTarget& t) {
    UnityClaim c;
    struct DropMade {   // a refused claim leaves no empty folder either
        const UnityClaim& c;
        ~DropMade() {
            if (!c.ok) remove_made(c.made);
        }
    } drop{c};
    if (!t.ok) {
        c.why = t.why.empty() ? "No export folder." : t.why;
        return c;
    }
    const fs::path parent = parent_of(t);
    if (!one_level_below(parent, t.folder)) {
        c.why = "The export folder isn't inside " + std::string(kUnityExportsDir) + ".";
        return c;
    }
    // Again, just before writing: the planning may be a while ago (a question in between).
    if (!no_links_down(t.project, t.folder, true, c.why)) return c;
    if (!make_checked_dirs(t.project, parent.lexically_relative(t.project), c.why, &c.made)) return c;
    std::error_code ec;
    if (t.kind == UnityKind::World) {
        c.folderHadMeta = has_meta(t.folder);
        // Made here, exclusively: a folder that appeared since the plan is not used.
        if (!fs::create_directory(long_path(t.folder), ec) || ec) {
            c.why = "Something else is now in " + t.assetsPath + ". Export again.";
            return c;
        }
        if (!real_folder(t.folder, false, c.why)) return c;
        c.writeTo = t.folder;
        c.ok = true;
        return c;
    }
    // The staging folder: new, made by this export alone (create_directory is exclusive).
    const fs::path exports = t.project / "Assets" / "Castlemist_Exports";
    for (int n = 1; n <= 99 && c.stage.empty(); ++n) {
        const fs::path s = exports / (std::string(kStagePrefix) + std::to_string(n));
        if (fs::create_directory(long_path(s), ec) && !ec) c.stage = s;
        ec.clear();
    }
    if (c.stage.empty()) {
        c.why = "Castlemist can't make a work folder in " + utf8(exports) +
                ". Close other exports, or delete the old .c<number> folders there.";
        return c;
    }
    c.writeTo = c.stage / from_utf8(t.name);
    if (!fs::create_directory(long_path(c.writeTo), ec) || ec) {
        c.why = "Castlemist can't make a work folder in " + utf8(c.stage) + ".";
        remove_tree(c.stage, ec);
        c.stage.clear();
        return c;
    }
    c.ok = true;
    return c;
}

UnityCommit commit_unity_export(const UnityTarget& t, const UnityClaim& claim) {
    UnityCommit c;
    if (!t.ok || !claim.ok) {
        c.why = "No export folder.";
        return c;
    }
    if (t.kind == UnityKind::World) return commit_world(t);
    // The staging folder goes however this ends: it is this export's alone.
    struct DropStage {
        const fs::path& stage;
        const std::vector<UnityMadeFolder>& made;
        ~DropStage() {
            std::error_code ec;
            if (!stage.empty()) remove_tree(stage, ec);
            remove_made(made);   // empty ones only: after a refused commit
        }
    } drop{claim.stage, claim.made};

    // What the export wrote, but no Blender file and no marker of its own.
    std::vector<std::pair<std::string, uint64_t>> staged;
    if (!list_tree(claim.writeTo, staged, c.why)) return c;
    staged.erase(std::remove_if(staged.begin(), staged.end(),
                                [](const auto& f) {
                                    const std::string leaf = f.first.substr(f.first.rfind('/') + 1);
                                    return ends_with_ci(leaf, ".blend") || ends_with_ci(leaf, ".blend1") ||
                                           leaf == kUnityMarker;
                                }),
                 staged.end());
    // Every file's path fits, before anything moves.
    size_t longest = 0;
    for (const auto& f : staged) longest = std::max(longest, (t.folder / from_utf8(f.first)).native().size());
    if (longest > kUnityFilePathMax) {
        c.why = too_long(t, longest);
        return c;
    }
    // The way down, then the folder: new and made now, or still this export's.
    if (!no_links_down(t.project, parent_of(t), false, c.why)) return c;
    std::error_code ec;
    bool made = false;
    if (!t.exists) {
        made = fs::create_directory(long_path(t.folder), ec) && !ec;
        if (!made) {
            c.why = "Something else is now in " + t.assetsPath + ". Export again.";
            return c;
        }
    }
    if (!real_folder(t.folder, false, c.why)) return c;
    const nlohmann::json old = read_marker(t.folder);
    if (t.exists && !marker_is(t.folder, t.kind, t.source)) {
        c.why = "Something else is now in " + t.assetsPath + ". Export again.";
        return c;
    }
    // No folder a file goes into may be a link (a reused folder's Textures, say).
    std::set<std::string> dirs;
    for (const auto& f : staged)
        for (size_t at = f.first.find('/'); at != std::string::npos; at = f.first.find('/', at + 1))
            dirs.insert(f.first.substr(0, at));
    for (const std::string& d : dirs)
        if (!real_folder(t.folder / from_utf8(d), true, c.why)) {
            if (made) fs::remove(long_path(t.folder), ec);
            return c;
        }

    Ledger ledger = marker_ledger(old);
    std::string failed;
    for (const auto& [rel, size] : staged) {
        const fs::path from = claim.writeTo / from_utf8(rel);
        const fs::path to = t.folder / from_utf8(rel);
        const fs::path relDir = from_utf8(rel).parent_path();
        if (!relDir.empty() && !make_checked_dirs(t.folder, relDir, failed)) break;
        const EntryKind k = entry_kind(to, ec);
        if (k == EntryKind::File) {
            // Written over only when Castlemist wrote it and nobody changed it since.
            const auto it = ledger.find(rel);
            std::error_code sec;
            const bool same = it != ledger.end() && !it->second.sha1.empty() &&
                              fs::file_size(long_path(to), sec) == it->second.size && !sec &&
                              file_sha1(to) == it->second.sha1;
            if (!same) {
                c.kept.push_back(rel);
                ledger.erase(rel);   // the user's now
                continue;
            }
        } else if (k != EntryKind::None) {
            c.kept.push_back(rel);
            ledger.erase(rel);
            continue;
        }
        LedgerEntry e;
        e.size = size;
        e.sha1 = file_sha1(from);
        if (!move_file(from, to, failed)) break;
        ledger[rel] = e;
        c.written.push_back(rel);
    }
    if (!write_marker(t.folder, t, ledger) && failed.empty())
        failed = "Castlemist couldn't update the export marker in " + utf8(t.folder) +
                 ". Some files may already have changed.";
    if (!failed.empty()) {
        c.why = failed;
        return c;
    }
    c.ok = true;
    return c;
}

void abandon_unity_export(const UnityTarget& t, const UnityClaim& claim) {
    if (!claim.ok) return;
    std::error_code ec;
    if (!claim.stage.empty()) {
        remove_tree(claim.stage, ec);
    } else if (t.kind == UnityKind::World && claim.writeTo == t.folder && !t.folder.empty()) {
        std::string why;
        if (no_links_down(t.project, t.folder, false, why)) {   // claimed new by this export
            remove_tree(t.folder, ec);
            if (!claim.folderHadMeta && entry_kind(t.folder, ec) == EntryKind::None) remove_meta(t.folder);
        }
    }
    remove_made(claim.made);
}

std::string unity_marker_source(const fs::path& folder) {
    const nlohmann::json j = read_marker(folder);
    return j.is_null() ? std::string() : j.value("source", "");
}

std::vector<std::string> unity_marker_files(const fs::path& folder) {
    std::vector<std::string> out;
    for (const auto& [path, e] : marker_ledger(read_marker(folder))) out.push_back(path);
    return out;
}

std::string unity_find_fbx(const fs::path& folder) {
    std::vector<DirEntry> entries;
    std::error_code ec;
    if (!list_entries(folder, entries, ec)) return {};
    std::vector<std::string> names;
    for (const DirEntry& e : entries) {
        if (e.kind != EntryKind::File) continue;
        const std::string n = utf8(e.path.filename());
        if (n.size() > 4 && lower_ascii(n.substr(n.size() - 4)) == ".fbx") names.push_back(n);
    }
    std::sort(names.begin(), names.end());
    return names.empty() ? std::string() : names.front();
}

std::string unity_files_listing(const std::vector<std::string>& files, size_t limit) {
    std::map<std::string, size_t> folders;
    std::vector<std::string> items;
    for (const std::string& f : files) {
        const std::string leaf = lower_ascii(f.substr(f.rfind('/') + 1));
        if (ends_with_ci(leaf, ".meta")) continue;
        const size_t slash = f.find('/');
        if (slash != std::string::npos) {
            ++folders[f.substr(0, slash)];
            continue;
        }
        if (f == kUnityMarker || ends_with_ci(leaf, ".log")) continue;   // Blender's log: not news
        items.push_back(f);
    }
    std::sort(items.begin(), items.end(), [](const std::string& a, const std::string& b) {
        return lower_ascii(a) < lower_ascii(b);
    });
    std::vector<std::pair<std::string, size_t>> dirs(folders.begin(), folders.end());
    std::sort(dirs.begin(), dirs.end(), [](const auto& a, const auto& b) { return lower_ascii(a.first) < lower_ascii(b.first); });
    for (const auto& [d, n] : dirs) items.push_back(d + "/ (" + std::to_string(n) + (n == 1 ? " file)" : " files)"));
    std::string out;
    for (size_t i = 0; i < items.size() && i < limit; ++i) out += (i ? ", " : "") + items[i];
    if (items.size() > limit) out += ", and " + std::to_string(items.size() - limit) + " more";
    return out;
}

const char* unity_missing_reason_name(extract::MissingTextureReason reason) {
    switch (reason) {
    case extract::MissingTextureReason::NoSource: return "NoSource";
    case extract::MissingTextureReason::NotInDat: return "NotInDat";
    case extract::MissingTextureReason::DecodeFailed: return "DecodeFailed";
    case extract::MissingTextureReason::WriteFailed: return "WriteFailed";
    }
    return "NoSource";
}

std::string unity_missing_reason_text(std::string_view reason) {
    if (reason == "NoSource") return "the material doesn't name a texture file";
    if (reason == "NotInDat") return "it isn't in your Gw2.dat";
    if (reason == "DecodeFailed") return "Castlemist couldn't read it";
    if (reason == "WriteFailed") return "Castlemist couldn't save it (try a shorter project path)";
    return std::string(reason);
}

void unity_add_missing_texture(UnityExportSummary& s, const std::string& what, std::string_view reason) {
    s.missingTextures.push_back(what + ": " + unity_missing_reason_text(reason));
}

void unity_add_texture_issues(UnityExportSummary& s, const std::vector<TextureIssue>& issues) {
    for (const TextureIssue& i : issues) {
        const std::string what =
            (i.material.empty() ? "Model " + std::to_string(i.modelFileId) : i.material) + " - " +
            (i.role.empty() ? std::string("texture") : i.role);
        unity_add_missing_texture(s, what, unity_missing_reason_name(i.reason));
    }
}

void unity_add_note(UnityExportSummary& s, const std::string& line) {
    if (!line.empty()) s.note += (s.note.empty() ? "" : "\n") + line;
}

void unity_apply_commit(UnityExportSummary& s, const UnityCommit& c) {
    s.written = c.written;
    s.kept = c.kept;
    if (!c.ok) {
        s.ok = false;
        if (s.error.empty()) s.error = c.why;
    }
}

std::string unity_export_message(const UnityExportSummary& s) {
    std::ostringstream m;
    const auto list = [](const std::vector<std::string>& v, size_t limit) {
        std::string out;
        for (size_t i = 0; i < v.size() && i < limit; ++i) out += (i ? ", " : "") + v[i];
        if (v.size() > limit) out += ", and " + std::to_string(v.size() - limit) + " more";
        return out;
    };
    if (!s.ok) {
        m << "The export didn't finish.\n\n" << (s.error.empty() ? std::string("Something went wrong.") : s.error);
        if (!s.assetsPath.empty()) m << "\n\nFolder: " << s.assetsPath;
        return m.str();
    }
    m << "Exported to your Unity project:\n" << s.assetsPath << "\n";
    if (const std::string files = unity_files_listing(s.written); !files.empty()) m << "\nWrote: " << files << "\n";
    if (s.replaced) m << "This replaced your last export of it.\n";
    if (!s.kept.empty())
        m << "You changed " << (s.kept.size() == 1 ? std::string("1 file") : std::to_string(s.kept.size()) + " files")
          << " there, so Castlemist kept yours: " << list(s.kept, 3) << "\n";
    if (s.renamed)
        m << (s.kind == UnityKind::World ? "This map was already in your project, so this copy has a new name.\n"
                                         : "That name was taken, so this export has a new name.\n");
    if (!s.missingTextures.empty()) {
        constexpr size_t kShown = 5;
        m << "\nMissing textures: " << s.missingTextures.size() << "\n";
        for (size_t i = 0; i < s.missingTextures.size() && i < kShown; ++i) m << "- " << s.missingTextures[i] << "\n";
        if (s.missingTextures.size() > kShown) m << "- and " << (s.missingTextures.size() - kShown) << " more\n";
    }
    if (!s.fbx) {
        const std::string why = s.fbxWhy.empty() ? std::string("Blender didn't run") : s.fbxWhy;
        const bool missing = why == "Blender wasn't found";
        if (s.fbxCount > 0)
            m << "\nOnly " << s.fbxCount << " .fbx " << (s.fbxCount == 1 ? "file was" : "files were")
              << " made: " << why << ". Models without an .fbx won't show in Unity.";
        else
            m << "\nNo .fbx: " << why << ". Unity needs the .fbx.";
        m << (missing ? " Install Blender 4.x, then export again.\n" : " Export again.\n");
    }
    if (s.kind == UnityKind::Avatar && !s.animator)
        m << "\nNo GW2 moves: " << (s.animatorWhy.empty() ? std::string("the animator wasn't made") : s.animatorWhy)
          << ".\n";
    if (!s.note.empty()) m << "\n" << s.note << "\n";
    m << "\nSwitch to Unity; it imports by itself.";
    switch (s.kind) {
    case UnityKind::World: m << "\nThen click Castlemist > Import World... and pick this folder."; break;
    case UnityKind::Npc:
        m << "\nThen open your map's scene and click Castlemist > Import NPC Model Folder (at the Scene view)...";
        break;
    case UnityKind::Avatar:
        m << "\nThen click the .fbx and click Castlemist > Avatar > Import Humanoid from Manifest.";
        break;
    case UnityKind::Model: break;
    }
    return m.str();
}

} // namespace castlemist::exportgltf
