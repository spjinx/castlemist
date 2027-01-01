/// @file
/// @brief Riders from the archive (castlemist/ripper/riders.h): all ten mounts with all ten bodies
///        have their clip files, the clips are as long as the mount's, and the seats are where the
///        game puts them.

#include "ripper_real_data.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/riders.h"

#include <cmath>
#include <cstdio>

using namespace castlemist::ripper;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;

namespace {

struct Mount {
    uint32_t type, model;
    const char* name;
    float seat[3];   ///< MountA at the start of the idle clip
};
constexpr Mount kMounts[] = {
    {0, 1768278, "jackal", {-1.4f, -1.8f, -85.7f}},   {1, 1818803, "griffon", {1.5f, 2.5f, -77.0f}},
    {2, 1750673, "springer", {-1.0f, 0.8f, -86.3f}},  {3, 1750290, "skimmer", {-0.1f, 25.0f, -57.3f}},
    {4, 1749836, "raptor", {-1.3f, -17.3f, -89.7f}},  {5, 1996517, "roller beetle", {-0.3f, 80.5f, -100.3f}},
    {6, 2109104, "warclaw", {1.5f, 2.6f, -77.4f}},    {7, 2135476, "skyscale", {2.2f, 1.7f, -71.5f}},
    {8, 2577407, "skiff", {-19.0f, 91.0f, -54.0f}},   {9, 2563852, "siege turtle", {0.4f, -16.0f, -171.0f}},
};

struct Archive {
    Gw2Dat dat;
    std::shared_ptr<const nlohmann::json> tpl;
    ex::AnimReadFile read;
    std::shared_ptr<const RiderLibrary> library;
};
Archive& archive() {
    const char* path = castlemist::test_ripper::real_dat();
    static Archive a;
    if (!a.library) {
        load_dat_file(a.dat, path);
        a.tpl = castlemist::tpl::get();
        a.read = ex::anim_file_reader(a.dat);
        a.library = read_rider_library(a.read);
    }
    CHECK(a.library != nullptr);
    return a;
}

std::vector<gr::PoseBone> bones_of(const ModelPreview& m) {
    std::vector<gr::PoseBone> out;
    for (const ModelJoint& j : m.joints) out.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    return out;
}
std::vector<std::string> names_of(const ModelPreview& m) {
    std::vector<std::string> out;
    for (const ModelJoint& j : m.joints) out.push_back(j.name);
    return out;
}
/// Its rig and all its own clips.
ModelPreview host(Archive& a, uint32_t file) {
    const std::vector<uint8_t> bytes = a.read(file);
    const auto rig = ex::build_anim_host(bytes, a.dat, *a.tpl);
    CHECK(rig != nullptr);
    ModelPreview out = *rig;
    ex::set_preview_clips(out, read_rider_clips({file}, *a.tpl, a.read));
    return out;
}
int clip(const ModelPreview& m, const char* name) {
    for (size_t i = 0; i < m.animClips.size(); ++i)
        if (ex::clip_name_token(m, i) == cm::tokenizeBoneName(name)) return static_cast<int>(i);
    return -1;
}

}  // namespace

CM_TEST(ripper_riders, ten_mounts_carry_ten_bodies) {
    Archive& a = archive();
    size_t pairs = 0, same = 0;
    for (const Mount& m : kMounts) {
        const RiderMount* mount = a.library->of(m.model);
        CHECK(mount != nullptr);
        CHECK_EQ(mount->type, m.type);
        for (const RiderSeat& s : mount->seats)
            std::printf("    %s seat: flags %x, on %s, %s, mount %s\n", m.name, s.flags, cm::labelName64(s.host_bone).c_str(),
                        s.clip ? cm::labelName64(s.clip).c_str() : "-", s.host_clip ? cm::labelName64(s.host_clip).c_str() : "-");
        CHECK_EQ(mount->people().size(), size_t(m.type == 8 ? 5 : m.type == 9 ? 2 : 1));
        CHECK(mount->seats.front().with_mount());
        const ModelPreview h = host(a, m.model);
        CHECK(may_have_seat(names_of(h)));
        const int idle = clip(h, "ummidle");
        CHECK(idle >= 0);
        std::vector<gr::PoseXform> pose;
        gr::composePose(bones_of(h), &h.animClips[static_cast<size_t>(idle)], 0.0f, pose);
        const int bone = ex::seat_bone(names_of(h), mount->seats.front().host_bone);
        CHECK(bone >= 0);
        const gr::PoseXform seat = ex::seat_pose(mount->pose(0, 2, 0), &pose[static_cast<size_t>(bone)], nullptr);
        std::printf("  %s: seat %.1f %.1f %.1f, root %.2f %.2f %.2f, root turn %.2f %.2f %.2f, clips %zu\n", m.name, seat.pos[0],
                    seat.pos[1], seat.pos[2], pose[0].pos[0], pose[0].pos[1], pose[0].pos[2], pose[0].lin[0], pose[0].lin[4],
                    pose[0].lin[8], h.animClips.size());
        for (int k = 0; k < 3; ++k) CHECK_NEAR(seat.pos[k], m.seat[k], 0.6);
        size_t other = 0;
        for (const ex::HostClipName& n : ex::host_clip_names(h))
            if (n.inside != n.listed) {
                ++other;
                if (other < 6) std::printf("    [%s] is called [%s] inside\n", cm::labelName64(n.listed).c_str(), cm::labelName64(n.inside).c_str());
            }
        std::printf("    %zu clips have another name inside\n", other);
        for (int race = 0; race < kRiderRaces; ++race)
            for (int sex = 0; sex < 2; ++sex) {
                const auto& files = mount->files[static_cast<size_t>(race)][static_cast<size_t>(sex)];
                CHECK(!files.empty());
                ModelPreview rider;
                ex::set_preview_clips(rider, read_rider_clips(files, *a.tpl, a.read));
                CHECK(clip(rider, "ummidle") >= 0);
                size_t none = 0;
                for (size_t i = 0; i < h.animClips.size(); ++i) {
                    const std::string name = cm::labelName64(ex::clip_name_token(h, i));
                    if (name.rfind("um", 0) != 0) continue;
                    const int c = clip(rider, name.c_str());
                    if (c < 0) {
                        ++none;
                        if (race == 2 && sex == 0) std::printf("      not there: [%s]\n", name.c_str());
                        continue;
                    }
                    ++pairs;
                    if (std::fabs(rider.animClips[static_cast<size_t>(c)].duration - h.animClips[i].duration) < 0.05f) ++same;
                    else if (race == 2) std::printf("      [%s] %.2f s, the rider's %.2f s\n", name.c_str(), h.animClips[i].duration, rider.animClips[static_cast<size_t>(c)].duration);
                }
                if (race == 2 && sex == 0) std::printf("    human man: %zu clips, %zu of the mount's not there\n", rider.animClips.size(), none);
            }
    }
    std::printf("  %zu pairs, %zu as long as each other\n", pairs, same);
    CHECK(pairs > 4500);
    CHECK(same * 100 >= pairs * 99);
}

CM_TEST(ripper_riders, chairs_have_a_seat_and_a_clip_of_their_own) {
    Archive& a = archive();
    size_t chairs = 0, clips = 0, both = 0;
    for (const auto& [model, mount] : a.library->by_model) {
        if (mount->type != kNotAMount) continue;
        ++chairs;
        if (mount->people().empty()) continue;
        const RiderSeat& s = mount->seats[mount->people().front()];
        if (!s.with_mount()) ++clips;
        int axes = 0;
        for (const float t : s.turn) axes += t != 0.0f;
        if (axes > 1) ++both;
    }
    std::printf("  %zu chairs and the like, %zu with a clip of the seat's own, %zu turned about two axes\n", chairs, clips, both);
    CHECK(clips > 200);
    const RiderMount* throne = a.library->of(1891833);
    CHECK(throne != nullptr);
    CHECK_EQ(cm::labelName64(throne->seats.front().clip), std::string("chairb"));
}

CM_TEST(ripper_riders, a_body_comes_with_the_clips_of_one_mount) {
    Archive& a = archive();
    const RiderMount* raptor = a.library->of(1749836);
    const RiderMount* skiff = a.library->of(2577407);
    CHECK(raptor && skiff);
    std::string error;
    const RiderWish norn = plain_rider(a.dat, 3, 1);
    const auto one = make_rider_scene(*raptor, {0}, norn, std::getenv("GW2_TEST_DAT"), error);
    CHECK_EQ(error, std::string());
    CHECK(one != nullptr);
    CHECK_EQ(one->places.size(), size_t(1));
    CHECK_EQ(one->places.front().own_clip, -1);
    CHECK(one->rest >= 0);
    CHECK(!one->body->meshes.empty());
    CHECK(one->body->animClips.size() < 200);
    const auto five = make_rider_scene(*skiff, skiff->people(), norn, std::getenv("GW2_TEST_DAT"), error);
    CHECK(five != nullptr);
    CHECK_EQ(five->places.size(), size_t(5));
    CHECK_EQ(five->places.front().own_clip, -1);
    for (size_t i = 1; i < 5; ++i) CHECK(five->places[i].own_clip >= 0);
}
