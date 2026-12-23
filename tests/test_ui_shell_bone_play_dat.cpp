/// @file
/// @brief Real-data check for the bone scale view (castlemist/ui/shell_bone_play.h): every
///        bone scale file has a model the game puts it on, and that model has its bones.
///        Needs GW2_TEST_INDEX_DB and GW2_TEST_DAT, and skips without them.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_bone_play.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace cmap = castlemist::cmap;
namespace gw2 = castlemist::test::gw2;
namespace ex = castlemist::extract;
using namespace castlemist::ui::shell;

CM_TEST(shell_bone_play_dat, every_file_has_a_model_with_its_bones) {
    const char* path = std::getenv("GW2_TEST_DAT");
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (castlemist::test::gate_data_free() || !path || !*path || !idx || !*idx)
        SKIP_NO_DATA("needs GW2_TEST_DAT and GW2_TEST_INDEX_DB");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    std::string err;
    const std::string s(idx);
    if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    db::bind_archive(db::archive_identity_of(dat).to_string());
    const std::vector<uint32_t> files = db::query_base_ids("", "bone", 0, false, false, 1000);
    std::vector<MftData> packs;
    std::vector<uint32_t> pack_files;
    for (uint32_t b : db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b - 1 >= dat.mft_data_list.size()) continue;
        packs.push_back(dat.mft_data_list[b - 1]);
        const std::vector<uint32_t> f = get_by_file_id(dat, b);
        pack_files.push_back(f.empty() ? 0 : *std::min_element(f.begin(), f.end()));
    }
    cmap::clear();
    cmap::build(path, packs, pack_files, nullptr);
    const auto is_model = [&](uint32_t file) {
        const uint32_t b = get_by_base_id(dat, file);
        return b && db::lookup(b).container == "MODL";
    };
    struct File {
        uint32_t base = 0;
        std::vector<uint32_t> models;
    };
    std::vector<File> found;
    double slowest = 0;
    for (uint32_t base : files) {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<BoneScaleUser> users;
        for (uint32_t file : get_by_file_id(dat, base))
            for (const cmap::ContentRef& r : cmap::users_of(file))
                if (r.type == 67 || r.type == cmap::CONTENT_TYPE_MOUNT_SKIN) users.push_back(cmap::resolve_all(r.type, r.id));
        found.push_back({base, rank_bone_scale_models(users, is_model)});
        slowest = std::max(slowest, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    cmap::clear();
    db::close();
    db::bind_archive("");
    CHECK(!found.empty());

    const auto source = emote_dat_source(path, castlemist::tpl::get(), {});
    EmoteResolver resolver(source);
    int with_model = 0, shown = 0, bones = 0, on_body = 0, whole = 0;
    std::map<std::string, int> kinds;
    for (const File& f : found) {
        with_model += f.models.empty() ? 0 : 1;
        if (f.models.empty()) continue;
        EmoteAsk ask;
        ask.body_only = true;
        ask.body_models = f.models;
        ask.timing.modelFileId = f.models.front();
        const EmotePlay p = resolver.resolve(ask);
        const BoneScaleEdit edit(ex::read_bone_scales(ex::anim_read_base(dat, f.base)));
        if (p.why != EmoteWhy::Ok) {
            std::printf("[bones] base %u: model %u: %s\n", f.base, f.models.front(), p.message.c_str());
            continue;
        }
        CHECK(p.body && !p.body->meshes.empty() && !p.clips && p.parts.empty());
        ++shown;
        ++kinds[!p.race.empty() ? "race body" : p.body_file == f.models.front() ? "own meshes" : "user of the skeleton"];
        const std::vector<bool> on = bones_on_body(*p.body, edit);
        const int have = static_cast<int>(std::count(on.begin(), on.end(), true));
        bones += static_cast<int>(on.size());
        on_body += have;
        whole += have == static_cast<int>(on.size()) ? 1 : 0;
        const BonePose pose = bone_scale_pose(*p.body, edit);
        std::printf("[bones] base %u: %s, %zu models, %d of %zu bones, %zu joints moved\n", f.base, p.label.c_str(),
                    f.models.size(), have, on.size(), pose.moved);
    }
    std::printf("[bones] %zu files, %d with a model, %d shown (%d with every bone), %d of %d bones on their body; slowest lookup %.0f ms\n",
                found.size(), with_model, shown, whole, on_body, bones, slowest * 1000);
    for (const auto& k : kinds) std::printf("[bones]   %s: %d\n", k.first.c_str(), k.second);
    CHECK_EQ(with_model, static_cast<int>(found.size()));
    // The 2026-12 archive: every file shows, and the bones a body lacks are 22 of 712.
    CHECK_EQ(found.size(), size_t(65));
    CHECK_EQ(shown, 65);
    CHECK_EQ(bones, 712);
    CHECK_EQ(on_body, 690);
}
