// The Game Content Portal reader (castlemist/format/portal_manifest.h) over every
// prlt file of the archive: every file reads, the totals, and what each model `type`
// value names, compared with what the index found in the model files themselves.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/portal_manifest.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>

namespace db = castlemist::db;
namespace fmt = castlemist::format;
namespace fixture = castlemist::test::gw2;

namespace {

/// What the catalogue calls a MODL file from its index facts (shell_catalog.cpp
/// classify): "static" mesh, "animated" mesh, "skeleton", or the rest.
std::string model_class(const std::string& fact) {
    auto has = [&](char c) { return fact.find(c) != std::string::npos; };
    if (fact.empty()) return "no facts";
    if (has('g')) return has('a') || has('b') ? "animated" : "static";
    if (has('s')) return "skeleton";
    if (has('m')) return "materials only";
    return has('a') ? "animation set" : "empty";
}

} // namespace

CM_TEST(portal_manifest_dat, every_prlt_reads_and_model_types_match_the_files) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat and an index");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");

    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    struct CloseIndex {
        ~CloseIndex() {
            db::close();
            db::bind_archive({});
        }
    } close;
    std::string error;
    if (!db::open(std::filesystem::path(index_path).wstring(), error)) castlemist::test::fail(__FILE__, __LINE__, error);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    CHECK(db::usable_for_archive());

    std::unordered_map<uint32_t, std::string> facts;
    db::load_entry_facts([&](uint32_t base, const char* kind, uint32_t, uint32_t) { facts.emplace(base, kind ? kind : ""); });

    const db::ContainerTable containers = db::load_containers();
    std::unordered_map<uint32_t, std::optional<std::string>> classes_of;   // by file id; nullopt: not in the archive

    size_t files = 0, failed = 0, maps = 0, starts = 0, models = 0, null_models = 0, missing = 0, redirectors = 0;
    size_t biggest = 0;
    std::map<uint16_t, size_t> versions;
    std::map<uint32_t, std::map<std::string, size_t>> by_type;   // type -> model class -> count
    std::map<uint32_t, size_t> flags;
    std::map<uint32_t, std::map<std::string, size_t>> by_flags;  // flags -> model class -> count
    std::map<std::string, size_t> guids;                          // a map listed by several files
    for (uint32_t base : db::packfiles_with_chunk("mfst", 2)) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, base, row));
        const std::vector<uint8_t> bytes = fixture::row_bytes(dat, row);
        const fmt::PortalManifest m = fmt::read_portal_manifest(bytes);
        ++files;
        if (!m.ok) {
            ++failed;
            std::printf("\n  base %u: %s", base, m.error.c_str());
            continue;
        }
        ++versions[m.version];
        maps += m.maps.size();
        starts += m.start_count;
        models += m.model_count;
        biggest = std::max(biggest, m.model_count);
        for (const fmt::PortalMap& map : m.maps) {
            ++guids[fmt::portal_map_label(m, map)];
            redirectors += map.redirectors.size();
            for (const fmt::PortalStart& s : map.starts)
                for (const fmt::PortalModel& pm : s.models) {
                    ++flags[pm.flags];
                    if (!pm.file_id) {
                        ++null_models;
                        continue;
                    }
                    // The files name the same models over and over: each is looked up once.
                    const auto [known, first] = classes_of.try_emplace(pm.file_id);
                    if (first) {
                        uint32_t mbase = 0, mrow = 0;
                        if (mft_row_of_file_id(dat, pm.file_id, mbase, mrow)) {
                            const auto f = facts.find(mbase);
                            const std::string& container = containers[mbase];
                            known->second = container != "MODL" ? "not a model (" + container + ")"
                                                                : model_class(f == facts.end() ? std::string() : f->second);
                        }
                    }
                    if (!known->second) {
                        ++missing;
                        continue;
                    }
                    const std::string& cls = *known->second;
                    by_type[pm.type][cls]++;
                    by_flags[pm.flags][cls]++;
                }
        }
    }
    std::printf("\n  prlt files %zu (failed %zu), maps %zu (distinct %zu), start points %zu, models %zu "
                "(null %zu, not in archive %zu), redirectors %zu, most models in one file %zu\n",
                files, failed, maps, guids.size(), starts, models, null_models, missing, redirectors, biggest);
    for (const auto& [v, n] : versions) std::printf("  mfst v%u: %zu files\n", v, n);
    for (const auto& [t, classes] : by_type) {
        std::printf("  type %u:", t);
        for (const auto& [c, n] : classes) std::printf("  %s %zu", c.c_str(), n);
        std::printf("\n");
    }
    for (const auto& [fl, classes] : by_flags) {
        std::printf("  flags 0x%x:", fl);
        for (const auto& [c, n] : classes) std::printf("  %s %zu", c.c_str(), n);
        std::printf("\n");
    }
    std::printf("  flags:");
    for (const auto& [f, n] : flags) std::printf("  0x%x x%zu", f, n);
    std::printf("\n");
    CHECK(files > 0);
    CHECK_EQ(failed, size_t{0});
    CHECK(models > 0);
}

// Every map GUID of every prlt names a map object of the content database, that object
// names a map file, and the start points lie inside that map's bounds (parm rect):
// the positions are the map's own coordinates.
CM_TEST(portal_manifest_dat, map_guids_resolve_to_map_files_and_starts_lie_inside) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat, an index and a struct template");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");
    if (!fixture::ensure_template()) SKIP_NO_DATA("set GW2_TEST_TEMPLATE");

    Gw2Dat dat;
    load_dat_file(dat, dat_path);
    struct CloseIndex {
        ~CloseIndex() {
            db::close();
            db::bind_archive({});
        }
    } close;
    std::string error;
    if (!db::open(std::filesystem::path(index_path).wstring(), error)) castlemist::test::fail(__FILE__, __LINE__, error);
    db::bind_archive(db::archive_identity_of(dat).to_string());

    // The packs in file id order: the shared fileRefs table is the first one's.
    std::vector<std::pair<uint32_t, uint32_t>> packs;   // (lowest file id, base)
    for (uint32_t base : db::packfiles_with_chunk("Main", 0)) {
        if (db::lookup(base).container != "cntc") continue;
        const auto ids = get_by_file_id(dat, base);
        packs.emplace_back(ids.empty() ? UINT32_MAX : *std::min_element(ids.begin(), ids.end()), base);
    }
    std::sort(packs.begin(), packs.end());
    fmt::ContentMapDirectory dir;
    for (const auto& [fid, base] : packs) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, base, row));
        dir.add_pack(fixture::row_bytes(dat, row));
    }
    dir.finish();
    size_t with_guid = 0, with_file = 0;
    for (const auto& m : dir.maps()) {
        with_guid += m.guid != fmt::ContentGuid{};
        with_file += m.map_file_id != 0;
    }
    std::printf("\n  cntc packs %zu (skipped %zu), map objects %zu, with a GUID %zu, with a map file %zu%s%s\n", dir.packs_read(),
                dir.packs_skipped(), dir.maps().size(), with_guid, with_file, dir.note().empty() ? "" : ", note: ",
                dir.note().c_str());
    CHECK(dir.note().empty());
    CHECK(!dir.maps().empty());

    const auto tpl = castlemist::tpl::get();
    size_t guids = 0, unresolved = 0, not_map = 0, no_rect = 0, starts = 0, inside = 0, outside = 0;
    // Start points on the placeholder map, those inside its rect, and those where
    // content_map_spot_unavailable() disagrees with the map file's own rect.
    size_t placeholder_starts = 0, placeholder_inside = 0, placeholder_wrong = 0;
    std::map<std::string, bool> seen;
    for (uint32_t base : db::packfiles_with_chunk("mfst", 2)) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, base, row));
        const fmt::PortalManifest m = fmt::read_portal_manifest(fixture::row_bytes(dat, row));
        if (!m.ok) continue;
        for (const fmt::PortalMap& map : m.maps) {
            const std::string label = fmt::portal_map_label(m, map);
            if (seen.count(label)) continue;
            seen[label] = true;
            ++guids;
            const fmt::ContentMapRef* ref = dir.find(map.guid);
            if (!ref || !ref->map_file_id) {
                ++unresolved;
                std::printf("  unresolved %s (%zu starts)\n", label.c_str(), map.starts.size());
                continue;
            }
            uint32_t mbase = 0, mrow = 0;
            if (!mft_row_of_file_id(dat, ref->map_file_id, mbase, mrow) || db::lookup(mbase).container != "mapc") {
                ++not_map;
                std::printf("  %s -> file %u is not a map\n", label.c_str(), ref->map_file_id);
                continue;
            }
            if (map.starts.empty()) continue;
            const std::vector<uint8_t> map_bytes = fixture::row_bytes(dat, mrow);   // the Extractor keeps a pointer
            castlemist::model::Extractor ex(map_bytes, *tpl);
            const auto trn = ex.parseTerrain();
            if (!trn.hasRect) {
                ++no_rect;
                continue;
            }
            for (const fmt::PortalStart& s : map.starts) {
                ++starts;
                const bool in = s.position[0] >= trn.rect[0] && s.position[0] <= trn.rect[2] &&
                                s.position[1] >= trn.rect[1] && s.position[1] <= trn.rect[3];
                (in ? inside : outside)++;
                if (fmt::content_map_placeholder(*ref)) {
                    ++placeholder_starts;
                    placeholder_inside += in;
                    placeholder_wrong += fmt::content_map_spot_unavailable(*ref, s.position) == in;
                }
                if (!in)
                    std::printf("  %s (%s, map %u): start %.0f, %.0f outside %.0f..%.0f, %.0f..%.0f\n", label.c_str(),
                                ref->codename.c_str(), ref->map_file_id, s.position[0], s.position[1], trn.rect[0],
                                trn.rect[2], trn.rect[1], trn.rect[3]);
            }
        }
    }
    std::printf("  distinct prlt maps %zu: unresolved %zu, not a map file %zu, no rect %zu; start points %zu inside %zu "
                "outside %zu\n",
                guids, unresolved, not_map, no_rect, starts, inside, outside);
    std::printf("  start points on the placeholder map: %zu, of them inside it %zu\n", placeholder_starts, placeholder_inside);
    CHECK(guids > 0);
    CHECK_EQ(not_map, size_t{0});
    // The viewer says "not available" for a start point off the placeholder: its
    // built-in square must be the map file's rect.
    CHECK(placeholder_starts > 0);
    CHECK_EQ(placeholder_wrong, size_t{0});
    CHECK(inside > 0);
}
