#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/format/collision_manifest.h"

#include <cstdio>
#include <filesystem>
#include <map>

namespace db = castlemist::db;
namespace fmt = castlemist::format;
namespace fixture = castlemist::test::gw2;

CM_TEST(collision_manifest_dat, indexed_chunk_resolves_to_models_and_collisions) {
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
    if (!db::open(std::filesystem::path(index_path).wstring(), error))
        castlemist::test::fail(__FILE__, __LINE__, error);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    CHECK(db::usable_for_archive());

    const auto status = db::status();
    const auto& provenance = status.clue_provenance;
    const bool has_manifest_clues = status.clue_tables && !provenance.starts_with("r1:") &&
                                    !provenance.starts_with("r2:");
    std::printf("\n  Index clue provenance: %s\n", provenance.empty() ? "(none)" : provenance.c_str());
    std::map<uint32_t, std::string> paths;
    db::load_model_asset_paths([&](uint32_t base, const char* path) { paths.try_emplace(base, path); });
    std::map<uint32_t, std::string> expected_paths;
    std::map<uint32_t, uint32_t> expected_links;
    std::map<uint32_t, uint32_t> link_base;  // model fileId -> its baseId
    std::map<uint32_t, uint32_t> base_link;  // model baseId -> first link for any of its fileIds
    size_t files = 0;
    for (uint32_t base : db::packfiles_with_chunk("main", 1)) {
        uint32_t row = 0;
        CHECK(mft_row_of_base_id(dat, base, row));
        std::vector<fmt::CollisionManifestEntry> entries;
        size_t dropped = 0;
        const auto result = fmt::read_collision_manifest(fixture::row_bytes(dat, row),
                                                          *castlemist::tpl::get(), entries, &dropped);
        if (result == fmt::CollisionManifestRead::NotManifest) continue;
        CHECK(result == fmt::CollisionManifestRead::Ok);
        CHECK(!entries.empty());
        const auto ids = get_by_file_id(dat, base);
        CHECK(!ids.empty());
        std::printf("\n  cmaC fileId %u, baseId %u, MFT row %u: %zu entries, %zu dropped paths\n",
                    ids.front(), base, row, entries.size(), dropped);
        bool sampled = false;
        for (const auto& entry : entries) {
            if (!entry.model_file_id) continue;
            uint32_t model = 0, target_row = 0;
            CHECK(mft_row_of_file_id(dat, entry.model_file_id, model, target_row));
            if (!entry.asset_path.empty()) expected_paths.try_emplace(model, entry.asset_path);
            if (!entry.collision_file_id) continue;
            uint32_t collision = 0;
            CHECK(mft_row_of_file_id(dat, entry.collision_file_id, collision, target_row));
            expected_links.try_emplace(entry.model_file_id, entry.collision_file_id);
            link_base.try_emplace(entry.model_file_id, model);
            base_link.try_emplace(model, entry.collision_file_id);
            if (!sampled) {
                CHECK_EQ(db::lookup(model).container, "MODL");
                CHECK_EQ(db::lookup(collision).container, "hvkC");
                sampled = true;
            }
        }
        ++files;
    }
    CHECK(files > 0);
    CHECK(!expected_paths.empty());
    CHECK(!expected_links.empty());
    if (has_manifest_clues) {
        CHECK_EQ(paths.size(), expected_paths.size());
        for (const auto& [model, path] : expected_paths) {
            const auto actual = paths.find(model);
            CHECK(actual != paths.end());
            CHECK_EQ(actual->second, path);
        }
        size_t aliases = 0;
        for (const auto& [model, collision] : expected_links) {
            const auto actual = db::model_collision_file_id(model);
            CHECK(actual.has_value());
            CHECK_EQ(*actual, collision);
            // The model's other fileIds, which the manifest does not list, find its link too.
            const uint32_t base = link_base.at(model);
            for (uint32_t alias : get_by_file_id(dat, base)) {
                if (expected_links.contains(alias)) continue;
                const auto via_alias = db::model_collision_file_id(alias);
                CHECK(via_alias.has_value());
                CHECK_EQ(*via_alias, base_link.at(base));
                ++aliases;
            }
        }
        std::printf("  Verified %zu indexed paths, %zu collision links and %zu links by fileId alias\n",
                    paths.size(), expected_links.size(), aliases);
    } else {
        CHECK(paths.empty());
        if (!expected_links.empty()) CHECK(!db::model_collision_file_id(expected_links.begin()->first));
        std::printf("  Raw manifest verified. Indexed paths and links require clue revision 3 or later.\n");
    }
}
