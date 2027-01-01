/// @file
/// @brief Real-data checks for Tools > Mounts and more (castlemist/ui/shell_mounts.h): each kind
///        shows a model, moves and wears dyes, and a rider hangs from a glider.
///        Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB, and skips without them.

#include "armor_real_data.h"
#include "test_framework.h"

#include "detail/mount_view.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_riders.h"

#include <array>
#include <cstdio>
#include <map>

using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = MountTool;

namespace {

struct Real {
    Gw2Dat dat;
    std::shared_ptr<const MountList> all;
    Tool::Host host = Tool::app_host();
};

Real& real() {
    static Real* ready = nullptr;
    if (ready) return *ready;
    const std::string path = test_armor::real_data().dat_path;   // the index and the content map; skips without them
    static Real r;
    load_dat_file(r.dat, path);
    const auto pack = [](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(r.dat, file);
        if (!base || base > r.dat.mft_data_list.size()) return {};
        const MftData& e = r.dat.mft_data_list[base - 1];
        return cntc::decompress_cntc(read_entry_bytes(r.dat.file_info.file_path, e), e.compression_flag != 0);
    };
    const MountContent content{collect::load_collectibles(pack), collect::load_more_skins(pack)};
    r.all = make_mount_list(content, name_mounts(content, cmap::text_source_of(r.dat), {}, {}));
    ready = &r;
    return r;
}

const MountThing* find(MountKind kind, size_t skip = 0) {
    for (const MountThing& t : real().all->list)
        if (t.kind == kind && skip-- == 0) return &t;
    return nullptr;
}

std::vector<MountMove> moves_of(const MountThing& t, size_t at, const ModelPreview& m) {
    std::vector<MoveClip> clips;
    for (size_t i = 0; i < m.animClips.size(); ++i) clips.push_back({m.animClips[i].name, m.animClips[i].duration, extract::clip_name_token(m, i)});
    return mount_moves(t.kind, clips, at < t.clips.size() ? t.clips[at] : 0);
}

} // namespace

CM_TEST(shell_mounts_dat, nearly_every_small_kind_shows_a_shape) {
    struct Count {
        size_t all = 0, named = 0, shape = 0, moves = 0, words = 0;
    };
    std::map<MountKind, Count> n;
    for (size_t i = 0; i < real().all->list.size(); ++i) {
        const MountThing& t = real().all->list[i];
        if (t.kind <= MountKind::Glider) continue;   // the mounts and gliders are too many for a test
        Count& c = n[t.kind];
        const size_t before = c.shape;
        ++c.all, c.named += !real().all->names[i].text.empty();
        for (size_t at = 0; at < t.models.size(); ++at) {
            const Tool::ModelAnswer a = real().host.model(&real().dat, t.models[at]);
            if (!a.model) continue;
            ++c.shape;
            const std::vector<MountMove> moves = moves_of(t, at, *a.model);
            c.moves += !moves.empty(), c.words += !moves.empty() && moves.front().group.empty();
            break;
        }
        if (c.shape == before) std::printf("  %s %u: no shape\n", mount_kind_word(t.kind), t.id);
    }
    for (const auto& [kind, c] : n)
        std::printf("  %s: %zu, named %zu, with a shape %zu, that move %zu, in words %zu\n", mount_kind_name(kind), c.all, c.named, c.shape, c.moves, c.words);
    CHECK(n[MountKind::JadeBot].shape >= 6);
    CHECK(n[MountKind::MailCarrier].shape >= 10);
    CHECK_EQ(n[MountKind::Door].shape, n[MountKind::Door].all);
    CHECK_EQ(n[MountKind::Door].moves, n[MountKind::Door].all);
    CHECK_EQ(n[MountKind::FishingRod].shape, n[MountKind::FishingRod].all);
    CHECK(n[MountKind::Tool].shape >= 95);
    CHECK(n[MountKind::Finisher].shape >= 40);
}

CM_TEST(shell_mounts_dat, a_first_skin_of_every_mount_walks_or_moves) {
    for (int k = 0; k < static_cast<int>(MountKind::Other); ++k) {
        const MountThing* t = find(static_cast<MountKind>(k));
        CHECK(t != nullptr);
        if (!t) continue;
        const Tool::ModelAnswer a = real().host.model(&real().dat, t->models.front());
        CHECK(a.model != nullptr);
        if (!a.model) continue;
        const std::vector<MountMove> moves = moves_of(*t, 0, *a.model);
        std::printf("  %s:", mount_kind_name(t->kind));
        for (const MountMove& m : moves) std::printf(" %s%s%s", m.group.c_str(), m.group.empty() ? "" : "/", (m.label + ";").c_str());
        std::printf("\n");
        const auto has = [&](const char* want) { return std::ranges::any_of(moves, [&](const MountMove& m) { return m.label == want && m.group.empty(); }); };
        CHECK(has("Stand"));
        CHECK(has("Run") || has("Sprint"));   // a skimmer has one speed
    }
}

CM_TEST(shell_mounts_dat, a_door_takes_other_dyes) {
    const MountThing* door = find(MountKind::Door);
    CHECK(door != nullptr);
    if (!door) return;
    const Tool::ModelAnswer a = real().host.model(&real().dat, door->models.front());
    CHECK(a.model != nullptr);
    if (!a.model) return;
    const std::array<bool, 4> shows = real().host.channels(*a.model);
    std::printf("  door slots %d %d %d %d, own dyes %u %u %u %u\n", shows[0], shows[1], shows[2], shows[3], door->dyes[0].color, door->dyes[1].color, door->dyes[2].color,
                door->dyes[3].color);
    CHECK(shows[0] || shows[1] || shows[2] || shows[3]);
    for (const collect::Dye& d : door->dyes) CHECK(d.color != 0);
    CHECK(real().host.dye(*a.model, {}) != nullptr);
}

CM_TEST(shell_mounts_dat, a_rider_hangs_from_a_glider) {
    const MountThing* glider = find(MountKind::Glider, 1);
    CHECK(glider != nullptr);
    if (!glider) return;
    const Tool::ModelAnswer a = real().host.model(&real().dat, glider->models.front());
    CHECK(a.model != nullptr);
    if (!a.model) return;
    for (int body = 0; body < 10; ++body) {
        Tool::RiderAsk ask;
        ask.file = glider->models.front(), ask.glider = true, ask.model = a.model;
        if (const auto held = real().all->gliders.find(ask.file); held != real().all->gliders.end()) ask.held = held->second;
        ask.who = static_cast<int>(RiderWho::First) + body;
        const Tool::RiderAnswer got = real().host.rider(&real().dat, ask);
        CHECK(got.scene != nullptr);
        if (!got.scene) {
            std::printf("  %s\n", got.note.c_str());
            continue;
        }
        const extract::RiderPlace& place = got.scene->places.front();
        const bool bone = std::ranges::any_of(got.scene->body->joints, [&](const ModelJoint& j) { return model::tokenizeBoneName(j.name) == place.seat.rider_bone; });
        std::printf("  %s: clip %d, bone %d\n", rider_choice_label(ask.who).c_str(), place.own_clip, bone);
        const ViewTurn turn = glider_turn(ask.held.bone);
        extract::RiderStage stage(got.scene);
        std::vector<granny::PoseBone> bones;
        for (const ModelJoint& j : a.model->joints) bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
        std::vector<granny::PoseXform> pose;
        granny::composePose(bones, nullptr, 0, pose);
        extract::RiderHost host;
        host.bones = &bones, host.pose = &pose;
        stage.step(host);
        CHECK(!stage.riders().empty());
        if (stage.riders().empty()) continue;
        // How far the two are turned from each other.
        const float* at = stage.riders().front().at.lin;
        float same = 0;
        for (size_t i = 0; i < 9; ++i) same += at[i] * turn[i];
        std::printf("   the cosine between the two turns: %.3f\n", (same - 1) / 2);
        CHECK((same - 1) / 2 > 0.9f);
        CHECK(place.own_clip >= 0);
        CHECK(bone);
    }
}
