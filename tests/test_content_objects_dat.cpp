/// @file
/// @brief Real-data checks for content objects (content_objects.h): the object hash rule on
///        objects whose names are known from the public API, the shipped name table, the
///        lookup's speed over every object, and `gw2dat_cli content --objects`.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. Exact counts are checked against the archive the
/// table was made from (36,743 namespace rows, 2026-12-22); another archive prints its own.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/ui/shell_content_tree.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace cs = castlemist::cschema;

namespace {

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

/// The decompressed content pack with @p file_id; empty when the archive has none.
std::vector<uint8_t> pack_bytes(Gw2Dat& dat, uint32_t file_id) {
    const uint32_t base = get_by_base_id(dat, file_id);
    if (base == 0 || base > dat.mft_data_list.size()) return {};
    const auto& row = dat.mft_data_list[base - 1];
    return castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row),
                                             row.compression_flag != 0);
}

struct Datastore {
    cs::ContentMetadata metadata;
    std::vector<cs::ContentObjectRow> objects;
    double read_ms = 0;
};

/// Every object of every pack, read once.
const Datastore& datastore() {
    static Datastore store;
    static bool loaded = false;
    if (loaded) return store;
    Gw2Dat& dat = shared_dat();
    const auto root = pack_bytes(dat, cs::CONTENT_ROOT_FILE_ID);
    const auto metadata = cs::parse_content_metadata(root);
    if (!metadata || !metadata->namespaces || !metadata->type_infos)
        castlemist::test::fail(__FILE__, __LINE__, "the root content pack has no type or namespace table");
    store.metadata = *metadata;
    const auto started = std::chrono::steady_clock::now();
    cs::walk_content_packs(root, store.metadata, [&](uint32_t file_id) { return pack_bytes(dat, file_id); },
                           [&](cs::ContentPackRows&& pack) {
                               store.objects.insert(store.objects.end(), pack.rows.begin(), pack.rows.end());
                           });
    store.read_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    loaded = true;
    return store;
}

bool measured_archive(const Datastore& store) { return store.metadata.namespaces->size() == 36743; }

} // namespace

// The hash rule, on objects whose names come from another source: the public API lists
// title 11 as "Master Crafter" and mini 293 as "Mini Chickenado". The objects with those
// data ids store the hash of exactly that text, with no folder in front.
CM_TEST(content_objects_dat, objects_named_by_the_public_api_store_the_hash_of_that_name) {
    const Datastore& store = datastore();
    const auto& namespaces = *store.metadata.namespaces;
    struct Known {
        uint32_t type, data_id;
        const char16_t* name;
    };
    for (const Known& known : {Known{73, 11, u"Master Crafter"}, Known{48, 293, u"Mini Chickenado"}}) {
        size_t found = 0;
        for (const auto& object : store.objects) {
            if (object.type != known.type || object.data_id != known.data_id) continue;
            ++found;
            const auto code = cs::mangle_name(known.name);
            CHECK(object.name_code == std::string(code.begin(), code.end()));
            // The same text with the folder in front is not what is stored.
            if (object.namespace_index < namespaces.size())
                CHECK(namespaces[object.namespace_index].name_code != code);
        }
        CHECK_EQ(found, 1u);
    }
}

CM_TEST(content_objects_dat, counts_objects_and_stored_names) {
    const Datastore& store = datastore();
    size_t stored = 0;
    std::set<std::string> codes;
    std::set<std::pair<uint32_t, std::string>> pairs;
    std::map<uint32_t, size_t> types, named_types;
    for (const auto& object : store.objects) {
        ++types[object.type];
        if (object.name_code.empty()) continue;
        ++stored;
        ++named_types[object.type];
        codes.insert(object.name_code);
        pairs.emplace(object.namespace_index, object.name_code);
        CHECK_EQ(object.name_code.size(), 5u);
    }
    std::printf("    %zu objects in %zu types (read in %.0f ms); %zu with a stored name in %zu types, "
                "%zu distinct codes, %zu distinct folder+code pairs\n",
                store.objects.size(), types.size(), store.read_ms, stored, named_types.size(), codes.size(),
                pairs.size());
    CHECK(store.objects.size() > 500'000);
    CHECK(stored * 2 > store.objects.size());  // most objects carry a name
    if (measured_archive(store)) {
        CHECK_EQ(store.objects.size(), 990226u);
        CHECK_EQ(stored, 611363u);
        CHECK_EQ(codes.size(), 522274u);
        CHECK_EQ(pairs.size(), 611292u);
        CHECK_EQ(types.size(), 324u);
    }
}

// Where each object's code name comes from, counted pack by pack (a root row is a row
// of the object's own pack). The untyped rule, used where only one pack is at hand, must
// find the same name as the type table for every object.
CM_TEST(content_objects_dat, a_code_name_is_the_objects_own_or_its_top_objects) {
    Gw2Dat& dat = shared_dat();
    const Datastore& store = datastore();
    const auto& types = *store.metadata.type_infos;
    size_t objects = 0, own = 0, no_field_owner = 0, null_owner = 0, none = 0, untyped_differs = 0;
    for (uint32_t offset = 0; offset < 64; ++offset) {
        const auto bytes = pack_bytes(dat, cs::CONTENT_ROOT_FILE_ID + offset);
        const auto rows = cs::read_content_objects(bytes, types, *store.metadata.namespaces);
        if (!rows) break;
        const auto untyped = cs::read_content_objects_untyped(bytes);
        CHECK(untyped.has_value() && untyped->size() == rows->size());
        if (!untyped || untyped->size() != rows->size()) return;
        for (size_t i = 0; i < rows->size(); ++i) {
            ++objects;
            const auto name = cs::content_code_name(*rows, i);
            const auto& row = (*rows)[i];
            const bool has_field = row.type < types.size() && types[row.type].name_offset.has_value();
            if (name.text.empty()) ++none;
            else if (!name.from_root) ++own;
            else if (has_field) ++null_owner;
            else ++no_field_owner;
            if (name.from_root) CHECK(row.name_code.empty());
            const auto other = cs::content_code_name(*untyped, i);
            if (other.text != name.text || other.from_root != name.from_root) ++untyped_differs;
        }
    }
    std::printf("    %zu objects: %zu with their own name; the top object's name for %zu of types without a "
                "name field and %zu with a null name; %zu without any; the untyped rule differs on %zu\n",
                objects, own, no_field_owner, null_owner, none, untyped_differs);
    CHECK_EQ(objects, store.objects.size());
    CHECK_EQ(untyped_differs, 0u);
    CHECK(own * 2 > objects);
    CHECK(none * 100 < objects);
    if (measured_archive(store)) {
        CHECK_EQ(own, 611363u);
        CHECK_EQ(no_field_owner, 233272u);
        CHECK_EQ(null_owner, 145056u);
        CHECK_EQ(none, 535u);
    }
}

// Every shipped name must label an object of this archive, and only by its hash. A game
// patch may drop some objects, so a small loss is allowed; a wrong table loses most.
CM_TEST(content_objects_dat, the_shipped_object_names_label_objects_of_the_archive) {
    const Datastore& store = datastore();
    const auto& namespaces = *store.metadata.namespaces;
    auto started = std::chrono::steady_clock::now();
    const cs::ContentObjectIndex index(namespaces);
    const double build_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    CHECK_FALSE(index.names().refused());

    started = std::chrono::steady_clock::now();
    size_t proven = 0, proven_folder = 0, fallback_code = 0, fallback_uid = 0, blank = 0;
    std::set<std::string> used;
    for (const auto& object : store.objects) {
        const cs::ContentObjectLabel label = index.label(object);
        proven_folder += label.folder_proven;
        CHECK_FALSE(label.folder.empty());
        if (label.name_proven) {
            ++proven;
            const std::u16string wide(label.name.begin(), label.name.end());
            const auto code = cs::mangle_name(wide);
            if (object.name_code != std::string(code.begin(), code.end()))
                castlemist::test::fail(__FILE__, __LINE__, "a proven name does not hash to its object: " + label.name);
            used.insert(std::string(label.folder) + "\t" + label.name);
        } else if (!object.name_code.empty()) {
            ++fallback_code;
            CHECK(label.name == "~" + object.name_code);
        } else if (object.uid) {
            ++fallback_uid;
            CHECK(label.name == "#" + std::to_string(*object.uid));
        } else {
            ++blank;
            CHECK(label.name.empty());
        }
    }
    const double label_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    std::printf("    index built in %.0f ms (%zu table names, %zu proven folders); %zu objects labelled in %.0f ms: "
                "%zu proven names, %zu ~code, %zu #uid, %zu blank; %zu objects in proven folders\n",
                build_ms, index.names().size(), index.proven_folders(), store.objects.size(), label_ms, proven,
                fallback_code, fallback_uid, blank, proven_folder);
    CHECK_EQ(proven + fallback_code + fallback_uid + blank, store.objects.size());
    CHECK(used.size() <= index.names().size());
    CHECK(used.size() * 100 >= index.names().size() * 97);
    CHECK(proven * 4 < store.objects.size());  // most objects stay unnamed: no over-claim
    // Listing every object must stay interactive (measured: well under a second each).
    CHECK(build_ms < 5000);
    CHECK(label_ms < 10000);
    if (measured_archive(store)) {
        CHECK_EQ(used.size(), index.names().size());
        CHECK(used.size() > 41'000);
        CHECK(index.proven_folders() > 7'400);
    }
    // Names the word model found, each borne out by what the game shows for the object: the
    // colour "Cyanide", the skin "Plated Focus", the item "Mini Nature Spirit", the skill
    // "Shredder Gyro".
    std::set<std::string> found;
    for (const std::string& name : used) found.insert(name.substr(name.find('\t') + 1));
    for (const char* name : {"Dye Cyanide", "Skin Plated Focus", "Item Mini Nature Spirit", "Engineer Utility Shredder Gyro"})
        CHECK(found.contains(name));

    // One object checked by hand: the region "Halloween" in Gw2.Common.Region.
    bool halloween = false;
    for (const auto& object : store.objects) {
        if (object.name_code != "dO9Px" || index.folder(object.namespace_index) != "Gw2.Common.Region") continue;
        const auto label = index.label(object);
        halloween = label.name == "Halloween" && label.name_proven && label.folder_proven;
    }
    CHECK(halloween);
}

// The object tree's store over the whole archive: the same objects as above, every one
// in the tree once, and fast enough to type in.
CM_TEST(content_objects_dat, the_object_tree_holds_every_object_and_filters_fast) {
    namespace sh = castlemist::ui::shell;
    Gw2Dat& dat = shared_dat();
    const Datastore& rows = datastore();
    const auto since = [](std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    size_t packs = 0;
    const auto t0 = std::chrono::steady_clock::now();
    const cs::ContentStoreLoad got = cs::load_content_objects([&](uint32_t file_id) { return pack_bytes(dat, file_id); },
                                                              [&](size_t done) { packs = done; });
    const double load_ms = since(t0);
    CHECK_EQ(got.error, std::string());
    CHECK(got.store != nullptr);
    if (!got.store) return;
    const auto store = got.store;
    const cs::ContentObjectStore& s = *store;
    std::printf("    %zu packs read into the store in %.0f ms: %zu objects, %zu parts, %zu folders under %zu roots, "
                "%zu file uses, about %.0f MB\n",
                packs, load_ms, s.size(), s.part_count(), s.folder_count(), s.root_folders().size(), s.file_use_count(),
                static_cast<double>(s.memory_bytes()) / 1e6);
    CHECK_EQ(s.size(), rows.objects.size());
    if (s.size() != rows.objects.size()) return;
    CHECK(s.memory_bytes() < 200'000'000);
    CHECK(s.file_use_count() > 100'000);
    if (measured_archive(rows)) CHECK_EQ(s.part_count(), 378328u);

    // The store keeps what the rows say, and an id names one object.
    const cs::ContentObjectIndex index(*rows.metadata.namespaces);
    std::vector<uint64_t> ids;
    size_t differ = 0;
    for (uint32_t i = 0; i < s.size(); ++i) {
        const auto id = s.id(i);
        ids.push_back(uint64_t{id.pack_file_id} << 32 | id.offset);
        if (i % 37) continue;
        const auto a = s.label(i), b = index.label(rows.objects[i]);
        differ += a.name != b.name || a.folder != b.folder || a.type != b.type || a.name_proven != b.name_proven ||
                  s.data_id(i) != rows.objects[i].data_id;
        for (const uint32_t f : s.files(i)) {
            const auto users = s.users_of(f);
            differ += std::find(users.begin(), users.end(), i) == users.end();
        }
    }
    CHECK_EQ(differ, 0u);
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());

    // Every top object is in one folder's list; every folder hangs under a root.
    size_t listed = 0, reached = 0;
    std::vector<uint32_t> open(s.root_folders().begin(), s.root_folders().end());
    while (!open.empty()) {
        const uint32_t f = open.back();
        open.pop_back();
        ++reached;
        listed += s.folder_objects(f).size();
        const auto kids = s.child_folders(f);
        open.insert(open.end(), kids.begin(), kids.end());
    }
    CHECK_EQ(reached, s.folder_count());
    CHECK_EQ(listed + s.part_count(), s.size());

    const auto run = [&](const char* what, const char* type, const char* name, sh::TreeShow show, std::vector<uint32_t> files = {}) {
        sh::TreeFilter f;
        f.type = type;
        f.name = name;
        f.show = show;
        f.files = std::move(files);
        const auto view = sh::filter_content_tree(s, f);
        sh::ContentTreeRows tree;
        const auto r0 = std::chrono::steady_clock::now();
        tree.show(store, view);
        const double rows_ms = since(r0);
        std::printf("    filter %-20s %6zu hits, %6zu objects with a row, %6.1f ms; %5zu open rows in %.1f ms\n", what, view->hits,
                    view->shown, view->ms, tree.rows().size(), rows_ms);
        CHECK(view->ms < 1500);
        return view;
    };
    const auto all = run("none", "", "", sh::TreeShow::All);
    CHECK_EQ(all->hits, s.size());
    size_t in_roots = 0;
    for (const uint32_t f : s.root_folders()) in_roots += all->folder_count[f];
    CHECK_EQ(in_roots + s.part_count(), s.size());
    const auto skills = run("type skill", "skill", "", sh::TreeShow::All);
    const auto e = run("name e", "", "e", sh::TreeShow::All);
    const auto both = run("type skill, name e", "skill", "e", sh::TreeShow::All);
    CHECK(both->hits > 0 && both->hits < skills->hits && both->hits < e->hits);
    run("name halloween", "", "halloween", sh::TreeShow::All);
    run("known folders", "", "", sh::TreeShow::NamedFolders);
    run("known names", "", "", sh::TreeShow::NamedObjects);
    run("nothing", "", "no such name", sh::TreeShow::All);
    for (uint32_t i = 0; i < s.size(); ++i)
        if (const auto files = s.files(i); !files.empty()) {
            const auto users = run("a file", "", "", sh::TreeShow::All, {files.front()});
            CHECK_EQ(users->hits, s.users_of(files.front()).size());
            break;
        }

    // The region checked by hand above is found by its name, in its folder.
    sh::TreeFilter f;
    f.type = "60";
    f.name = "halloween";
    f.show = sh::TreeShow::NamedObjects;
    sh::ContentTreeRows tree;
    tree.show(store, sh::filter_content_tree(s, f));
    bool found = false;
    for (const sh::TreeRow& r : tree.rows())
        if (r.kind != sh::TreeRow::Folder && s.label(r.id).name == "Halloween")
            found = s.folder_path(s.folder_of(r.id)) == "Gw2.Common.Region";
    CHECK(found);
}

#ifdef CM_GW2DAT_CLI
namespace {
/// Run gw2dat_cli with @p args; its stdout, and its exit code in @p rc.
std::string run_cli(const std::string& args, int& rc) {
    const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" " + args + " 2>NUL\"";
    std::string out;
    FILE* p = _popen(cmd.c_str(), "rb");
    if (!p) return out;
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    rc = _pclose(p);
    return out;
}
} // namespace

CM_TEST(content_objects_dat, cli_lists_objects_with_type_folder_and_name_filters) {
    Gw2Dat& dat = shared_dat();
    const Datastore& store = datastore();
    const std::string quoted = "\"" + dat.file_info.file_path + "\"";
    int rc = -1;
    std::string out = run_cli("content --dat " + quoted + " --objects --type 60 --folder Gw2.Common.Region "
                              "--name hallow", rc);
    CHECK_EQ(rc, 0);
    nlohmann::json j = nlohmann::json::parse(out, nullptr, false);
    CHECK(j.is_object());
    if (!j.is_object()) return;
    CHECK(j.value("ok", false));
    CHECK_EQ(j["summary"].value("objects", size_t{0}), store.objects.size());
    CHECK_EQ(j["summary"].value("matched", size_t{0}), size_t{1});
    CHECK_FALSE(j["summary"].value("truncated", true));
    CHECK_EQ(j["objects"].size(), size_t{1});
    if (j["objects"].size() == 1) {
        const auto& object = j["objects"][0];
        CHECK_EQ(object.value("type", 0u), 60u);
        CHECK_EQ(object.value("folder", std::string()), std::string("Gw2.Common.Region"));
        CHECK(object.value("folder_proven", false));
        CHECK_EQ(object.value("name", std::string()), std::string("Halloween"));
        CHECK(object.value("name_proven", false));
        CHECK_EQ(object.value("code", std::string()), std::string("dO9Px"));
        CHECK(object.contains("pack") && object.contains("offset"));
    }
    size_t types_total = 0;
    for (const auto& type : j["types"]) types_total += type.value("objects", size_t{0});
    CHECK_EQ(types_total, store.objects.size());

    // A type by its label, proven names only, cut by --limit.
    out = run_cli("content --dat " + quoted + " --objects --type minipet --proven --limit 2", rc);
    CHECK_EQ(rc, 0);
    j = nlohmann::json::parse(out, nullptr, false);
    CHECK(j.is_object());
    if (!j.is_object()) return;
    CHECK(j["summary"].value("matched", size_t{0}) > 2);
    CHECK_EQ(j["objects"].size(), size_t{2});
    CHECK(j["summary"].value("truncated", false));
    for (const auto& object : j["objects"]) {
        CHECK_EQ(object.value("type", 0u), 48u);
        CHECK_EQ(object.value("type_name", std::string()), std::string("Minipet"));
        CHECK(object.value("name_proven", false));
    }

    // Guesses are marked and never counted as proven.
    out = run_cli("content --dat " + quoted + " --objects --guess-names --name-source devtools --name Global "
                  "--no-known-names", rc);
    CHECK_EQ(rc, 0);
    j = nlohmann::json::parse(out, nullptr, false);
    CHECK(j.is_object());
    if (!j.is_object()) return;
    CHECK_EQ(j["summary"].value("proven_names", size_t{1}), size_t{0});
    CHECK(j.contains("name_guesses"));
    CHECK(j["name_guesses"].value("expected_incidental_matches", 0.0) > 0.0);
    for (const auto& object : j["objects"]) {
        CHECK_FALSE(object.value("name_proven", true));
        if (object.value("name", std::string()).front() != '~') CHECK(object.value("name_guess", false));
    }
}
#endif
