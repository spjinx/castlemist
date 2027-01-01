/// @file
/// @brief The walker's body in the Map window (detail/map_window_body.h).

#include "detail/map_window_body.h"

#include "detail/app_state.h"
#include "detail/cinematic_scene.h"
#include "detail/map_body_parts.h"
#include "detail/map_window_feet.h"
#include "detail/map_window_loader.h"
#include "detail/map_window_sounds.h"
#include "detail/map_window_steps.h"
#include "detail/map_window_travel.h"
#include "detail/model_textures.h"
#include "detail/ride_picks.h"

#include "castlemist/character/closet_store.h"
#include "castlemist/extract/aim_pose.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/rider_scene.h"
#include "castlemist/extract/seat_pose.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/move_data.h"
#include "castlemist/ripper/riders.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ripper/travel_figure.h"
#include "castlemist/ui/char_closet.h"
#include "castlemist/ui/char_wardrobe_link.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/ground_kinds.h"
#include "castlemist/world/terrain.h"
#include "castlemist/world/walk.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <string_view>
#include <thread>

namespace castlemist::ui {

namespace ch = castlemist::character;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gr = castlemist::granny;
namespace rn = castlemist::render;
namespace rp = castlemist::ripper;
namespace w = castlemist::world;
using w::Ride;

namespace {

constexpr wchar_t kWhoPref[] = L"MapWindowBody";
constexpr uint32_t kAnimations = 184788;     // the game's one file of animation machines
constexpr int kBodyTexture = 2048;           // a texture is at most this wide
constexpr size_t kTexturesATick = 6;         // handed to the card between two pictures
constexpr float kRadians = 0.01745329f;

/// The usual skin of each mount (gw2-engine-riding-and-gear.md, chapter 1); by Ride.
constexpr uint32_t kMountModels[w::kRides] = {0, 1749836, 1750673, 1750290, 1768278, 1818803, 1996517, 2109104, 2135476, 2563852, 2577407};

// Ours: about what a body turns as it leans, inches over its feet.
constexpr float kMiddle = 40.0f, kMountMiddle = 60.0f;
// The round shadow, inches; the game takes the radius of the body.
constexpr float kShadow = 34.0f, kMountShadow = 75.0f, kShadowDark = 0.5f, kShadowHigh = 400.0f;

std::wstring wide_text(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

/// One model with what it plays.
struct Figure {
    rn::WorldBodyModel body;
    ModelTextures textures;
    rp::MoveModel moves;
    std::vector<gr::PoseBone> bones;   ///< of body.model
    uint32_t ownFrom = 0, ownTo = 0;   ///< the numbers of its own textures
    uint32_t script = 0;               ///< its sounds'
    SoundWearer who;                   ///< a character's
};
/// What is loaded by itself: the body (Ride::Foot), each mount, and the glider last.
constexpr size_t kWings = w::kRides, kFigures = kWings + 1;
struct Loaded {
    uint64_t ticket = 0;
    size_t what = 0;
    std::optional<RidePick> pick;                  ///< the skin that was asked for; none: the first one
    std::shared_ptr<const Figure> figure;
    uint64_t hangs = 0;                            ///< the glider's: the name of the body's bone
    int clip = -1;                                 ///< the glider's
    bool other = false;                            ///< that skin can not be shown: this is the first one
    std::shared_ptr<const ex::RiderScene> rider;   ///< on a mount
    std::string error;
};

std::vector<gr::PoseBone> bones_of(const ModelPreview& m) {
    std::vector<gr::PoseBone> out;
    out.reserve(m.joints.size());
    for (const ModelJoint& j : m.joints) out.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    return out;
}

/// What all threads of one window share.
struct Work {
    std::shared_ptr<Gw2Dat> dat;
    uint64_t archive = 0, gen = 0;
    std::atomic<bool> stop{false};
    std::atomic<uint32_t> nextTexture{kOwnBodyTexture};
    std::array<std::atomic<uint64_t>, kFigures> newest{};   ///< the last ticket for each: an older one is not loaded any more

    std::mutex build;   ///< one body or mount at a time: what is below is for its holder
    rp::CharacterComposer composer;
    ex::AnimGraphView graph;
    std::shared_ptr<const rp::RiderLibrary> riders;

    std::mutex m;
    std::vector<Loaded> done;
    std::shared_ptr<const StepSet> steps;                   ///< what its steps leave, once
    uint64_t stepsOf = 0;                                   ///< the ticket of the body they are of; 0: not read yet
    std::vector<std::pair<uint64_t, std::shared_ptr<const RideStepSet>>> rideSteps;   ///< the same of mounts, by their tickets
    std::optional<castlemist::composite::Composite> comp;   ///< for a saved look
    bool compDone = false;

    bool over() const { return stop || mapwin_generation() != gen; }
    ex::AnimReadFile reader() const { return ex::anim_file_reader(*dat); }
    const nlohmann::json& tpl() const { return *castlemist::tpl::get_or_auto_load(); }
};

/// @p comes_and_goes: all its textures get numbers of their own, so that they can go again with it and the map's stay.
void make_ready(Work& work, Figure& f, const std::shared_ptr<ModelPreview>& model, bool comes_and_goes = false) {
    uint32_t next = work.nextTexture;
    f.ownFrom = next;
    f.textures = own_model_textures(*model, next, kBodyTexture);
    const std::vector<uint32_t> files = model_texture_files(*model);
    ModelTextures read(files.size());
    std::atomic<size_t> turn{0};
    shell::cine_share_work([&] {
        for (size_t i = turn++; i < files.size() && !work.over(); i = turn++)
            if (files[i] < kOwnTexture) read[i] = shell::cine_decode(*work.dat, files[i], kBodyTexture);
    });
    for (size_t i = 0; i < files.size(); ++i) {
        if (!read[i]) continue;
        if (comes_and_goes) {
            auto own = std::make_shared<CappedTexture>(*read[i]);
            own->fileId = next++;
            for (ModelTextureCPU& t : model->textures)
                if (t.fileId == files[i]) t.fileId = own->fileId;
            read[i] = std::move(own);
        }
        f.textures.push_back(std::move(read[i]));
    }
    f.ownTo = work.nextTexture = next;
    f.body.model = model;
    f.body.prep = rn::prepare_world_model_shared(*model, true);
    f.body.parts = rn::cut_actor_shared(*model);
    f.bones = bones_of(*model);
}

rp::MoveModel moves_of(Work& work, uint32_t file, Ride ride) {
    if (!work.graph.ok) work.graph = ex::read_anim_graph(work.reader()(kAnimations), work.tpl());
    return rp::load_move_model(file, work.graph, [&] { return travel_library(work.dat, work.archive, [&] { return work.over(); }); },
                               work.tpl(), work.reader(), [&] { return work.over(); }, 0, ride);
}

rp::AssemblyOptions body_options(const rp::RiderWish& wish, Work& work) {
    rp::AssemblyOptions o = wish.look;
    o.cancel = &work.stop;
    o.weapons = rp::WeaponPlacement::Stowed;
    o.hide_covered_body = true;
    o.keep_covered_body = false;
    o.game_materials = true;
    o.metres = o.vrchat = o.research = o.live = false;
    o.animations = true;
    o.clip_select.clear();
    o.clip_prefixes.clear();
    o.only_clips.clear();
    o.clip_files.clear();
    return o;
}

/// The first glider: the game hangs it on this bone of the body. It has no clip of its own; another's is called "glider".
struct GliderModel { uint32_t file; const char* bone; const char* clip; };
constexpr GliderModel kGlider{958811, "cholsterback", "glider"};

void load_body(Work& work, const rp::RiderWish& wish, Loaded& out) {
    const ex::CharacterBody* race = ex::character_body(wish.manifest.race, wish.manifest.gender);
    if (!race) throw std::runtime_error("no such body");
    auto f = std::make_shared<Figure>();
    f->moves = moves_of(work, race->model, Ride::Foot);
    if (!f->moves.error.empty()) throw std::runtime_error(f->moves.error);

    // The clips come with the body: they are set to its build there.
    rp::AssemblyOptions o = body_options(wish, work);
    for (const rp::MoveClip& c : f->moves.setup.clips)
        if (!c.parts()) o.only_clips.push_back(c.token);
    auto model = std::make_shared<ModelPreview>();
    const rp::AssemblyReport report = work.composer.compose(wish.manifest, work.dat->file_info.file_path, *model, o);
    if (!report.ok) throw std::runtime_error(report.error.empty() ? "the body could not be put together" : report.error);
    rp::glow_into_diffuse(*model);
    auto clips = std::make_shared<std::vector<gr::Anim>>(*f->moves.clips);
    for (size_t i = 0; i < clips->size(); ++i) {
        const auto same = std::find(model->animClipTokens.begin(), model->animClipTokens.end(), f->moves.setup.clips[i].token);
        const size_t at = static_cast<size_t>(same - model->animClipTokens.begin());
        if (same != model->animClipTokens.end() && at < model->animClips.size()) (*clips)[i] = std::move(model->animClips[at]);
    }
    f->moves.clips = std::move(clips);
    model->animClips.clear();
    model->animClipTokens.clear();
    make_ready(work, *f, model);
    f->script = race->script;
    f->who.body = race;
    for (const auto& p : report.parts) {
        if (p.name == "Coat") f->who.chest = p.mesh;
        if (p.name == "Leggings") f->who.legs = p.mesh;
        if (p.name == "Boots") f->who.boots = p.mesh;
    }
    out.figure = std::move(f);
}

void load_wings(Work& work, const RidePick* pick, Loaded& out) {
    ModelLoadOptions how{/*wantGame=*/true, /*decodeTextures=*/false};
    how.bakeSurfaces = false;
    const auto wings = load_model_by_fileid(*work.dat, pick ? pick->file : kGlider.file, how);
    if (!wings || wings->meshes.empty()) throw std::runtime_error("the glider could not be read");
    if (pick) dye_skin(*wings, dye_choices(*pick));
    auto g = std::make_shared<Figure>();
    out.hangs = pick && pick->bone ? pick->bone : cm::tokenizeBoneName(kGlider.bone);
    const uint64_t clip = pick && pick->clip ? pick->clip : cm::tokenizeBoneName(kGlider.clip);
    constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
    for (size_t i = 0; i < wings->animClips.size(); ++i) {
        const uint64_t t = ex::clip_name_token(*wings, i);
        if ((t & kName) == (clip & kName) && (out.clip < 0 || t >> 60 == 8)) out.clip = static_cast<int>(i);
    }
    g->moves.clips = std::make_shared<const std::vector<gr::Anim>>(wings->animClips);
    make_ready(work, *g, wings, true);
    out.figure = std::move(g);
}

void load_mount(Work& work, const rp::RiderWish& wish, const RidePick* pick, Loaded& out) {
    const uint32_t first = kMountModels[out.what], file = pick ? pick->file : first;
    auto f = std::make_shared<Figure>();
    f->moves = moves_of(work, file, static_cast<Ride>(out.what));
    if (!f->moves.error.empty()) throw std::runtime_error(f->moves.error);
    ModelLoadOptions how{/*wantGame=*/true, /*decodeTextures=*/false};
    how.resolveAnimImports = false;
    how.aimSettings = true;   // the groups of legs are in it
    how.bakeSurfaces = false;
    const auto model = load_model_by_fileid(*work.dat, file, how);
    if (!model || model->meshes.empty()) throw std::runtime_error("the mount could not be read");
    shell::cine_drop_standins(*model);
    model->animClips.clear();
    if (pick) dye_skin(*model, dye_choices(*pick));
    make_ready(work, *f, model, true);
    f->script = model->soundScript;

    if (!work.riders) work.riders = rp::read_rider_library(work.reader(), [&] { return work.over(); });
    const rp::RiderMount* mount = work.riders ? work.riders->of(file) : nullptr;
    if (!mount && work.riders) mount = work.riders->of(first);   // a skin the list leaves out
    const std::vector<size_t> seats = mount ? mount->people() : std::vector<size_t>{};
    if (!seats.empty()) {
        rp::AssemblyOptions o = body_options(wish, work);
        o.clip_files = mount->files[static_cast<size_t>(wish.race)][static_cast<size_t>(wish.sex)];
        const bool named = mount->seats[seats[0]].with_mount();
        if (!named && mount->seats[seats[0]].clip) o.only_clips = {mount->seats[seats[0]].clip};
        auto body = std::make_shared<ModelPreview>();
        const rp::AssemblyReport report = work.composer.compose(wish.manifest, work.dat->file_info.file_path, *body, o);
        if (!report.ok) throw std::runtime_error(report.error.empty() ? "the rider could not be put together" : report.error);
        body->meshes.clear();   // it is drawn with the walker's model
        body->textures.clear();
        body->gameMaterials.clear();
        auto scene = std::make_shared<ex::RiderScene>();
        for (size_t i = 0; i < body->animClips.size(); ++i) scene->clip_names.push_back(ex::clip_name_token(*body, i));
        const auto clip_of = [&](uint64_t token) {
            const auto it = std::find(scene->clip_names.begin(), scene->clip_names.end(), token);
            return it == scene->clip_names.end() ? -1 : static_cast<int>(it - scene->clip_names.begin());
        };
        for (size_t i = 0; i < f->moves.clips->size(); ++i)
            scene->host_names.push_back({cm::tokenizeBoneName((*f->moves.clips)[i].name), f->moves.setup.clips[i].token});
        scene->rest = clip_of(cm::tokenizeBoneName("ummidle"));
        ex::RiderPlace p;
        p.seat = mount->pose(seats[0], wish.race, wish.sex);
        if (!named) p.own_clip = clip_of(mount->seats[seats[0]].clip);
        scene->places.push_back(p);
        scene->body = std::move(body);
        out.rider = std::move(scene);
    }
    out.figure = std::move(f);
}

/// A mount or the glider in the skin that was picked; when that one can not be shown, the first one.
void load_skin(Work& work, const rp::RiderWish& wish, Loaded& out) {
    const auto one = [&](const RidePick* pick) { out.what == kWings ? load_wings(work, pick, out) : load_mount(work, wish, pick, out); };
    if (out.pick) {
        try {
            return one(&*out.pick);
        } catch (const std::exception&) {   // said in MapWinBody::note()
        }
        const uint64_t ticket = out.ticket;
        out = {.ticket = ticket, .what = out.what, .pick = out.pick, .other = true};
        if (work.over()) return;
    }
    one(nullptr);
}

/// Turns about the up axis, then tilts about @p middle over the feet; from the model's space to the map's.
gr::PoseXform placed(const float feet[3], float heading, float pitch, float roll, float middle) {
    // A model looks along -y with its left at +x, and up is -z.
    const float a = (heading + 90.0f) * kRadians, p = pitch * kRadians, r = roll * kRadians;
    const float up[9] = {std::cos(a), -std::sin(a), 0, std::sin(a), std::cos(a), 0, 0, 0, 1};
    const float side[9] = {1, 0, 0, 0, std::cos(p), -std::sin(p), 0, std::sin(p), std::cos(p)};
    const float along[9] = {std::cos(r), 0, -std::sin(r), 0, 1, 0, std::sin(r), 0, std::cos(r)};
    gr::PoseXform out;
    float tilt[9];
    gr::detail::poseM3Mul(side, along, tilt);
    gr::detail::poseM3Mul(up, tilt, out.lin);
    const float centre[3] = {0, 0, -middle};
    float moved[3];
    gr::detail::poseM3Vec(out.lin, centre, moved);
    for (int k = 0; k < 3; ++k) out.pos[k] = feet[k] + centre[k] - moved[k];
    return out;
}
gr::PoseXform after(const gr::PoseXform& outer, const gr::PoseXform& inner) {
    gr::PoseXform out;
    gr::detail::poseM3Mul(outer.lin, inner.lin, out.lin);
    gr::detail::poseM3Vec(outer.lin, inner.pos, out.pos);
    for (int k = 0; k < 3; ++k) out.pos[k] += outer.pos[k];
    return out;
}

rn::CineActorDraw drawn(int model, const gr::PoseXform& at, const std::vector<gr::PoseBone>& bones, const std::vector<gr::PoseXform>& pose, float shows) {
    rn::CineActorDraw a;
    a.model = model;
    a.opacity = shows;
    for (size_t c = 0; c < 3; ++c) {
        for (size_t r = 0; r < 3; ++r) a.world[c * 4 + r] = at.lin[r * 3 + c];
        a.world[12 + c] = at.pos[c];
    }
    a.world[15] = 1;
    a.palette.resize(bones.size() * 16);
    for (size_t i = 0; i < bones.size(); ++i) {
        if (i < pose.size()) gr::skinMatrix(bones[i], pose[i], &a.palette[i * 16]);
        else
            for (size_t k = 0; k < 16; k += 5) a.palette[i * 16 + k] = 1;
    }
    return a;
}

std::vector<gr::MixLayer> layers_of(const std::vector<rp::MoveLayer>& play) {
    std::vector<gr::MixLayer> out;
    for (const rp::MoveLayer& l : play) out.push_back({l.clip, l.time, l.weight, l.additive, l.yaw * kRadians});
    return out;
}

/// The bone a glider hangs on: by its name, else where the first glider does.
size_t wings_bone(const std::vector<gr::PoseBone>& bones, uint64_t name) {
    for (const uint64_t want : {name, cm::tokenizeBoneName(kGlider.bone)})
        for (size_t i = bones.size(); i-- > 0;)
            if (cm::tokenizeBoneName(bones[i].name) == want) return i;
    return bones.size();
}

/// The legs the game puts on the ground, by the rig's own list; most mounts have none in it.
void set_feet(ex::FootPose& feet, const Figure& f) {
    std::vector<uint64_t> joints;
    std::vector<int> parents;
    ex::FootPose::Pose rest;
    for (const gr::PoseBone& b : f.bones) {
        joints.push_back(cm::tokenizeBoneName(b.name));
        parents.push_back(b.parent);
        rest.push_back(b.invWorld ? ex::bind_pose(b.invWorld) : gr::PoseXform{});
    }
    feet.set_rig(f.body.model->rigProps, f.body.model->aimSettings, joints, std::move(parents), rest);
}

/// How tall a body stands, by the highest bone of it.
float height_of(const std::vector<gr::PoseBone>& bones) {
    float top = 0;
    for (const gr::PoseBone& b : bones)
        if (b.invWorld) top = std::max(top, -ex::bind_pose(b.invWorld).pos[2]);
    return top;
}

/// The race as the game's lists of effects have it: "HumanMale".
std::string race_word(const ex::CharacterBody& b) {
    std::string race = b.race, sex = b.sex;
    for (std::string* s : {&race, &sex})
        if (!s->empty() && (*s)[0] >= 'a' && (*s)[0] <= 'z') (*s)[0] = static_cast<char>((*s)[0] - 'a' + 'A');
    return race + sex;
}

/// The meshes the clips that play hide now.
std::vector<int> hidden_parts(const Figure& f, const std::vector<gr::MixLayer>& layers) {
    std::vector<int> out;
    if (!f.moves.clip_parts || std::ranges::all_of(*f.moves.clip_parts, [](const auto& t) { return t.empty(); })) return out;
    const std::vector<ex::ClipShare> shares = ex::clip_shares(layers);
    for (const ModelMeshCPU& mesh : f.body.model->meshes)
        if (mesh.visBone && !ex::bone_visible_in(*f.moves.clip_parts, shares, mesh.visBone)) out.push_back(mesh.sourceIndex);
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

}   // namespace

// --------------------------------------------------------------- who walks --

std::wstring walk_who_text(const WalkWho& who) {
    if (who.kind == WalkWho::Kind::Nobody) return L"none";
    if (who.kind == WalkWho::Kind::Look) return L"look " + std::wstring(who.look.begin(), who.look.end());
    return L"plain " + std::to_wstring(who.race) + L" " + std::to_wstring(who.sex);
}

std::optional<WalkWho> walk_who_from(const std::wstring& text) {
    WalkWho who;
    if (text == L"none") {
        who.kind = WalkWho::Kind::Nobody;
        return who;
    }
    if (text.starts_with(L"look ")) {
        who.kind = WalkWho::Kind::Look;
        for (const wchar_t c : text.substr(5)) {
            if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z'))) return std::nullopt;
            who.look += static_cast<char>(c);
        }
        return who.look.empty() || who.look.size() > 32 ? std::nullopt : std::optional(who);
    }
    if (text.size() != 9 || !text.starts_with(L"plain ") || text[7] != L' ') return std::nullopt;
    who.race = text[6] - L'0', who.sex = text[8] - L'0';
    return who.race >= 0 && who.race < rp::kRiderRaces && (who.sex == 0 || who.sex == 1) ? std::optional(who) : std::nullopt;
}

std::wstring walk_who_label(const WalkWho& who) {
    if (who.kind == WalkWho::Kind::Nobody) return L"No body";
    if (who.kind == WalkWho::Kind::Look) return L"Saved look";
    return wide_text(rp::rider_race_name(who.race)) + (who.sex ? L", female" : L", male");
}

std::vector<SavedLook> saved_looks() {
    ch::ClosetStore closet(ch::default_closet_file());
    std::string error;
    closet.load(error);   // what can be read of it is there all the same
    std::vector<SavedLook> out;
    for (const ch::ClosetLook& l : closet.looks()) out.push_back({l.id, wide_text(l.name)});
    return out;
}

WalkWho first_walk_who(const std::vector<SavedLook>& looks) {
    if (const auto kept = walk_who_from(read_ui_pref_string(kWhoPref)))
        if (kept->kind != WalkWho::Kind::Look || std::ranges::any_of(looks, [&](const SavedLook& l) { return l.id == kept->look; })) return *kept;
    WalkWho who;
    if (!looks.empty()) who.kind = WalkWho::Kind::Look, who.look = looks.front().id;
    return who;
}

void keep_walk_who(const WalkWho& who) { write_ui_pref_string(kWhoPref, walk_who_text(who)); }

std::vector<WhoChoice> who_choices(const WalkWho& now, const std::vector<SavedLook>& looks) {
    std::vector<WhoChoice> all;
    const auto add = [&](const WalkWho& who, const std::wstring& text) { all.push_back({who, text, who == now}); };
    WalkWho nobody = now;
    nobody.kind = WalkWho::Kind::Nobody;
    add(nobody, L"No body");
    constexpr size_t kMost = 30;   // more would not fit on the screen
    const size_t first = all.size();
    for (size_t i = 0; i < std::min(looks.size(), kMost); ++i) {
        WalkWho who;
        who.kind = WalkWho::Kind::Look;
        who.look = looks[i].id;
        add(who, looks[i].name);
    }
    if (looks.empty()) all.push_back({{}, L"Your saved looks (none yet: make one in Character Creation)", false, false});
    all[first].group = true;
    const size_t plain = all.size();
    for (int race = 0; race < rp::kRiderRaces; ++race)
        for (int sex = 0; sex < 2; ++sex) {
            const WalkWho who{WalkWho::Kind::Plain, race, sex, {}};
            add(who, walk_who_label(who));
        }
    all[plain].group = true;
    return all;
}

std::optional<WalkWho> ask_who(HWND owner, HWND button, const std::vector<WhoChoice>& all) {
    if (all.empty()) return std::nullopt;
    const HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].group) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        std::wstring safe;   // one & would mark a letter
        for (const wchar_t c : all[i].text) safe += c == L'&' ? std::wstring(L"&&") : std::wstring(1, c);
        AppendMenuW(menu, MF_STRING | (all[i].on ? MF_CHECKED : 0) | (all[i].can ? 0 : MF_GRAYED), static_cast<UINT_PTR>(i + 1), safe.c_str());
    }
    RECT r{};
    GetWindowRect(button, &r);
    const int got = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, r.left, r.bottom, 0, owner, nullptr);
    DestroyMenu(menu);
    if (got <= 0 || static_cast<size_t>(got) > all.size()) return std::nullopt;
    return all[static_cast<size_t>(got) - 1].who;
}

std::vector<WalkStep> walk_steps(const std::string& text) {
    std::vector<WalkStep> out;
    std::istringstream in(text);
    std::string word;
    while (in >> word) {
        const size_t colon = word.find(':');
        const std::string what = word.substr(0, colon), rest = colon == std::string::npos ? std::string() : word.substr(colon + 1);
        WalkStep s;
        const int numbers = std::sscanf(rest.c_str(), "%f,%f,%f", &s.v[0], &s.v[1], &s.v[2]);
        static constexpr std::pair<const char*, WalkStep::Kind> kWords[] = {{"ride", WalkStep::Ride}, {"turn", WalkStep::Turn}, {"look", WalkStep::Look},
                                                                           {"away", WalkStep::Away}, {"go", WalkStep::Go},     {"shot", WalkStep::Shot},
                                                                           {"bench", WalkStep::Bench}, {"skin", WalkStep::Skin}};
        const auto known = std::ranges::find_if(kWords, [&](const auto& k) { return what == k.first; });
        if (known != std::end(kWords)) {
            s.kind = known->second;
            const int needs = s.kind == WalkStep::Go ? 3 : s.kind == WalkStep::Skin ? 2 : s.kind == WalkStep::Shot ? 0 : 1;
            if (std::max(numbers, 0) < needs || ((s.kind == WalkStep::Ride || s.kind == WalkStep::Skin) && !(s.v[0] >= 0 && s.v[0] < w::kRides))) continue;
            if (s.kind == WalkStep::Bench) s.v[0] = std::clamp(s.v[0], 1.0f, 600.0f);
        } else {
            constexpr std::string_view kKeys = "wasdqefg", kMoves = "jcm";   // in the order of MapWinKey, MapWinMove
            bool all = numbers == 1 && !what.empty();
            for (const char c : what) {
                if (const size_t k = kKeys.find(c); k != std::string_view::npos) s.keys[k] = true;
                else if (const size_t v = kMoves.find(c); v != std::string_view::npos) s.moves[v] = true;
                else all = all && c == '-';
            }
            if (!all) continue;
            s.v[0] = std::clamp(s.v[0], 0.0f, 600.0f);
        }
        out.push_back(s);
    }
    return out;
}

const char* step_word(const std::string& code) {
    static constexpr std::pair<const char*, const char*> kWords[] = {
        {"ceramic", "crm"}, {"glass", "crm"}, {"clay", "cla"}, {"coin", "con"}, {"dirt", "drt"}, {"grass", "grs"}, {"weeds", "grs"}, {"leaves", "grs"},
        {"metalhollow", "mth"}, {"metalgrate", "mth"}, {"metalsolid", "mts"}, {"woodhollow", "wdh"}, {"woodthin", "wdh"}, {"woodsolid", "wds"},
        {"ice", "ice"}, {"icesliding", "ice"}, {"jade", "jad"}, {"lava", "lav"}, {"mud", "mud"}, {"puddle", "pud"}, {"sand", "snd"}, {"wading", "wad"},
        {"snow", "snw"}, {"stone", "stn"}, {"rock", "stn"}, {"water", "wtr"},
    };
    for (const auto& [kind, word] : kWords)
        if (code == kind) return word;
    return "drt";
}

/// What a mount plays now as its list of marks names it: a part of a clip as the whole one.
std::vector<ex::RideClip> ride_clips(const std::vector<rp::MoveClip>& clips, std::vector<rp::MoveLayer> layers, const std::vector<rp::MoveLayer>& still) {
    std::vector<ex::RideClip> out;
    std::erase_if(layers, [](const rp::MoveLayer& l) { return !(l.weight > 0); });
    layers.insert(layers.end(), still.begin(), still.end());   // the turtle's jets show in one without weight
    for (const rp::MoveLayer& l : layers) {
        if (l.clip < 0 || static_cast<size_t>(l.clip) >= clips.size()) continue;
        const rp::MoveClip& clip = clips[static_cast<size_t>(l.clip)];
        ex::RideClip c{clip.token & 0x0FFFFFFFFFFFFFFFull, l.time, l.weight, clip.duration, 0};
        for (const rp::MoveClip& whole : clips) {
            if (!whole.parts() || (l.clip != whole.start && l.clip != whole.loop && l.clip != whole.end)) continue;
            const auto length = [&](int part) { return part >= 0 ? clips[static_cast<size_t>(part)].duration : 0.0f; };
            c.name = whole.token & 0x0FFFFFFFFFFFFFFFull;
            c.begins = l.clip == whole.start ? 0 : length(whole.start) + (l.clip == whole.end ? length(whole.loop) : 0);
            c.time += c.begins, c.duration += c.begins;
            break;
        }
        const auto same = std::ranges::find(out, c.name, &ex::RideClip::name);
        if (same == out.end()) out.push_back(c);
        else if (same->weight < c.weight) *same = c;
    }
    return out;
}

// ---------------------------------------------------------------- the body --

struct MapWinBody::Impl {
    struct Shown {
        uint64_t ticket = 0;      ///< of its load; 0: not asked for
        std::optional<RidePick> pick;
        std::shared_ptr<const Figure> figure;
        uint64_t hangs = 0;
        int clip = -1;
        bool other = false;       ///< Loaded::other
        std::unique_ptr<rp::TravelFigure> moves;
        std::unique_ptr<ex::RiderStage> rider;
        std::unique_ptr<ModelSounds> sounds;
        shell::MoveHearing hearing;
        gr::PoseMixer mixer;
        ex::FootPose feet;
        std::vector<gr::PoseXform> pose;   ///< the mixer's, with the feet on the ground
        MapWinRideSteps steps;             ///< a mount's
        std::shared_ptr<const RideStepSet> stepsComing;
        size_t stepsSent = 0;
        enum class Steps : uint8_t { NotAsked, Asked, Came } stepsAre = Steps::NotAsked;
        int gpu = -1;
        size_t sent = 0;          ///< of its textures
        bool failed = false;
        bool asked() const { return ticket != 0; }
        bool there() const { return gpu >= 0; }
    };
    std::shared_ptr<Work> work = std::make_shared<Work>();
    WalkWho who{WalkWho::Kind::Nobody};
    uint64_t tickets = 0;
    std::optional<rp::RiderWish> wish;     ///< known once a saved look was read
    bool compAsked = false;
    std::array<Shown, kFigures> all;       ///< by Ride, then the glider; the first is the body itself
    std::array<std::unique_ptr<Shown>, kFigures> next;   ///< another skin on its way: the old one stays till it is here
    bool waits = false;                    ///< for the names of the game's things: a skin's dyes are in them
    std::wstring trouble;
    float glides = 0;                      ///< how open the glider is, 0..1
    float gliderTime = 0;
    Ride ride = Ride::Foot;
    float heading = 0, pitch = 0, roll = 0, middle = 0;
    double seconds = 0;
    float unheard = 0;                     ///< the seconds since hear()
    const w::WorldScene* groundOf = nullptr;
    w::GroundTable ground;
    std::string groundNow;                 ///< the kind under the last step
    MapWinSteps steps;
    std::shared_ptr<const StepSet> stepsComing;
    size_t stepsSent = 0;                  ///< of its textures
    uint64_t stepsAsked = 0;               ///< the ticket of the body they were asked for
    std::chrono::steady_clock::time_point stepsNext{};   ///< when to look again whether the names are there
    float tall = 0;                        ///< of the body

    /// The pose a figure is drawn in: as its clips have it, and on foot with the hips, legs and soles on the map's ground.
    static void stand(Shown& s, const gr::PoseXform& at, bool stands, float dt, const WalkGround& on) {
        s.pose = s.mixer.pose();
        if (!s.feet.can_stand()) return;
        if (!on.hulls) return s.feet.release();
        s.feet.advance(s.pose, ground_on_map(at, *on.hulls), dt, false, stands, stands);
        s.feet.apply(s.pose);
        s.feet.apply_chains(s.pose);
    }

    /// The kind of ground at @p feet, or as far as @p reach under them, as the map writes it; "none" where there is none.
    std::string ground_at(const float feet[3], const WalkGround& on, float reach = kReach) {
        if (!on.scene || !on.hulls) return "none";
        if (groundOf != on.scene) ground = w::ground_table(*on.scene), groundOf = on.scene;
        const auto hit = under(feet, on, reach);
        if (!hit) return "none";
        const uint16_t row = hit->source == w::HitSource::Terrain ? w::terrain_surface_at(on.scene->terrain, hit->point[0], hit->point[1]) : hit->surface;
        return ground.kinds[ground.of(row)].code;
    }
    static constexpr float kReach = 20;   // over and under, as the game looks for it; up is -Z
    static std::optional<w::RayHit> under(const float at[3], const WalkGround& on, float reach = kReach) {
        const float from[3] = {at[0], at[1], at[2] - kReach}, down[3] = {0, 0, 1};
        return on.hulls ? on.hulls->raycast(from, down, kReach + reach) : std::nullopt;
    }
    /// The dust and the prints of its steps: read once for a body, when the effects are on and the game's names are there.
    void want_steps(rn::WorldView& view) {
        if (stepsComing) {
            ModelTextures some;
            for (; stepsSent < stepsComing->textures.size() && some.size() < kTexturesATick; ++stepsSent) some.push_back(stepsComing->textures[stepsSent]);
            if (!some.empty()) return view.add_textures(some);
            steps.set(std::exchange(stepsComing, nullptr));
        }
        const uint64_t body = all[0].ticket;
        if (stepsAsked == body || !view.effects()) return;
        if (const auto now = std::chrono::steady_clock::now(); now < stepsNext) return;
        else stepsNext = now + std::chrono::seconds(1);
        if (!content_map_usable()) return;
        stepsAsked = body;
        acquire_content_map_reader();
        std::shared_ptr<void> names(nullptr, [](void*) { release_content_map_reader(); });
        start([body, figure = all[0].figure, names = std::move(names)](Work& work) {
            std::shared_ptr<const StepSet> got;
            try {
                std::lock_guard<std::mutex> lock(work.build);
                if (work.newest[0] != body || work.over()) return;
                uint32_t next = work.nextTexture;
                got = read_steps(work.dat, race_word(*figure->who.body), figure->bones, next, kBodyTexture);
                work.nextTexture = next;
            } catch (const std::exception&) {   // then its steps leave nothing
            }
            std::lock_guard<std::mutex> lock(work.m);
            work.steps = std::move(got), work.stepsOf = body;
        });
    }
    bool steps_loading() const {
        return stepsComing || (stepsAsked && stepsAsked != stepsCame) ||
               std::ranges::any_of(all, [](const Shown& s) { return s.stepsComing || s.stepsAre == Shown::Steps::Asked; });
    }
    /// The same of the mount @p what, once that is here.
    void want_ride_steps(rn::WorldView& view, size_t what) {
        Shown& s = all[what];
        if (!s.there()) return;
        if (s.stepsComing) {
            ModelTextures some;
            for (; s.stepsSent < s.stepsComing->textures.size() && some.size() < kTexturesATick; ++s.stepsSent) some.push_back(s.stepsComing->textures[s.stepsSent]);
            if (!some.empty()) return view.add_textures(some);
            s.steps.set(std::exchange(s.stepsComing, nullptr));
        }
        if (s.stepsAre != Shown::Steps::NotAsked || !view.effects()) return;
        s.stepsAre = Shown::Steps::Asked;
        start([what, ticket = s.ticket, figure = s.figure](Work& work) {
            std::shared_ptr<const RideStepSet> got;
            try {
                std::lock_guard<std::mutex> lock(work.build);
                if (work.over()) return;
                std::vector<uint64_t> clips;
                for (const rp::MoveClip& c : figure->moves.setup.clips) clips.push_back(c.token);
                uint32_t next = work.nextTexture;
                if (figure->moves.marks) got = read_ride_steps(*work.dat, *figure->moves.marks, figure->bones, clips, next, kBodyTexture);
                work.nextTexture = next;
            } catch (const std::exception&) {   // then it leaves nothing
            }
            std::lock_guard<std::mutex> lock(work.m);
            work.rideSteps.emplace_back(ticket, std::move(got));
        });
    }
    uint64_t stepsCame = 0;

    /// Where a figure stands on the map, and the ground there.
    ex::TrailMap trail_map(const w::Traveler& traveler, const float feet[3], const WalkGround& on) const {
        ex::TrailMap map;
        map.at = placed(feet, heading, pitch, roll, middle);
        map.ground = [&on](const std::array<float, 3>& at) {
            ex::GroundAt g;
            if (const auto hit = under(at.data(), on)) {
                g.there = true, g.height = -hit->point[2];
                std::copy(hit->normal, hit->normal + 3, g.normal);
            }
            return g;
        };
        map.water = feet[2] - traveler.walker().depth();
        return map;
    }
    /// What the mount leaves where it is now.
    void leave_ride_steps(Shown& mount, const w::Traveler& traveler, float dt, const WalkGround& on) {
        if (!mount.steps.on()) return;
        const w::TravelNow now = traveler.now();
        const std::vector<ex::RideClip> playing = ride_clips(mount.figure->moves.setup.clips, mount.moves->runner().layers(), mount.moves->runner().still());
        float under[3];
        traveler.walker().feet(under);
        const float floats = std::max(under[2] - now.feet[2], 0.0f);   // a skimmer, over what carries it
        ex::TrailMap map = trail_map(traveler, now.feet, on);
        map.water += floats;
        const w::MountMover* mover = traveler.mover();
        const bool swims = now.place == w::MountPlace::OnWater;
        ex::RideTrail::Now n;
        n.seconds = dt;
        n.playing = &playing;
        n.rig = &mount.figure->bones;
        n.pose = &mount.pose;
        n.map = &map;
        n.grounded = now.grounded || swims;
        n.above = n.grounded ? 0.0f : traveler.walker().height();
        // The water is its ground when that is what lies under it. Deep in it nothing splashes.
        const float deep = traveler.walker().depth();
        groundNow.clear();
        if (now.place == w::MountPlace::UnderWater) groundNow = "none";
        else if (swims || deep > 0 || -deep < n.above + 1.0f) groundNow = "water", n.ground = ex::kRideWater;
        else if (groundNow = ground_at(now.feet, on, n.above + floats + kReach); groundNow != "none") n.ground = ex::ride_ground(step_word(groundNow));
        n.on = [mover](const std::string& name) {
            // LIKELY: while its boost is on, the skiff has that one's wake alone.
            constexpr const char *kWake = "UvQS8.l2rB4", *kBoost = "UvQS8.7C/fg";
            return mover && mover->wears(name) && !(name == kWake && mover->wears(kBoost));
        };
        mount.steps.step(n);
    }
    /// All that lies on the map now.
    rn::WorldFootsteps left_there() const {
        rn::WorldFootsteps out;
        steps.add_to(out);
        for (const Shown& s : all) s.steps.add_to(out);
        return out;
    }

    /// What the steps of the body leave where it is now.
    void leave_steps(const w::Traveler& traveler, bool walks, float dt, const WalkGround& on) {
        const Shown& body = all[0];
        if (!steps.on() || body.pose.size() != body.figure->bones.size()) return;
        const w::TravelNow now = traveler.now();
        std::vector<ex::TrailClip> playing;
        if (walks)
            for (const gr::MixLayer& l : body.mixer.layers())
                if (l.clip >= 0 && !l.additive && static_cast<size_t>(l.clip) < body.figure->moves.clips->size())
                    playing.push_back({&(*body.figure->moves.clips)[static_cast<size_t>(l.clip)], l.time, l.weight});
        const ex::TrailMap map = trail_map(traveler, now.feet, on);
        const float deep = traveler.walker().depth();
        ex::Trail::Now n;
        n.seconds = dt;
        n.playing = &playing;
        n.rig = &body.figure->bones;
        n.pose = &body.pose;
        groundNow = playing.empty() || !now.grounded ? std::string() : ground_at(now.feet, on);
        n.ground = groundNow.empty() ? ex::StepGround::Other : wet_ground(dust_ground(groundNow), deep, tall);
        n.map = &map;
        steps.step(n);
    }

    void start(std::function<void(Work&)> run) {
        std::thread([work = this->work, run = std::move(run)] {
            MapWinLiveThread live;
            run(*work);
        }).detach();
    }
    void load(size_t what, Shown& into, std::optional<RidePick> pick, std::shared_ptr<void> names) {
        into.ticket = work->newest[what] = ++tickets;
        into.pick = pick;
        start([what, pick, ticket = tickets, wish = this->wish, who = this->who, names = std::move(names)](Work& work) {
            Loaded out;
            out.ticket = ticket, out.what = what, out.pick = pick;
            try {
                std::lock_guard<std::mutex> lock(work.build);
                if (work.newest[what] != ticket) return;
                const rp::RiderWish body = wish ? *wish : rp::plain_rider(*work.dat, who.race, who.sex);
                if (!work.over()) what == 0 ? load_body(work, body, out) : load_skin(work, body, out);
            } catch (const std::exception& e) {
                out.error = e.what();
            } catch (...) {
                out.error = "it could not be read";
            }
            std::lock_guard<std::mutex> lock(work.m);
            work.done.push_back(std::move(out));
        });
    }
    static size_t pick_place(size_t what) { return what == kWings ? kGliderPick : what; }
    /// A mount or the glider, in the skin that is picked now: loads it when it is not here yet, or another one is.
    void want(size_t what) {
        const std::optional<RidePick> pick = ride_pick(pick_place(what));
        const Shown& last = next[what] ? *next[what] : all[what];
        if (last.asked() && last.pick == pick) return;
        std::shared_ptr<void> names;
        if (pick && pick->dyed()) {
            const CmapEnsure e = ensure_content_map(nullptr);
            waits = e == CmapEnsure::Building || e == CmapEnsure::Started;
            if (waits) return;
            if (e == CmapEnsure::Ready) {
                acquire_content_map_reader();
                names = std::shared_ptr<void>(nullptr, [](void*) { release_content_map_reader(); });
            }
        }
        if (all[what].there()) {
            next[what] = std::make_unique<Shown>();
            return load(what, *next[what], pick, std::move(names));
        }
        all[what] = {};
        load(what, all[what], pick, std::move(names));
    }
    /// The new skin instead of the old one. The view has no way to take one body out: the others go in again.
    void change(rn::WorldView& view, size_t what) {
        const std::shared_ptr<const Figure> old = all[what].figure;
        const RideStepSet* had = all[what].stepsComing ? all[what].stepsComing.get() : all[what].steps.what();
        const std::optional<std::pair<uint32_t, uint32_t>> left = had ? std::optional(std::pair(had->from, had->to)) : std::nullopt;
        all[what] = std::move(*next[what]);
        next[what].reset();
        view.clear_bodies(old->ownFrom, old->ownTo);
        if (left) view.clear_bodies(left->first, left->second);
        for (Shown& s : all)
            if (s.there() || &s == &all[what]) s.gpu = view.add_body(s.figure->body);
    }
    /// A saved look as the ripper takes it, once the archive's list of races and the names of the game's things are read.
    void find_look() {
        if (!compAsked) {
            compAsked = true;
            start([](Work& work) {
                std::optional<castlemist::composite::Composite> comp;
                try {
                    comp = rp::load_composite(*work.dat);
                } catch (...) {
                }
                std::lock_guard<std::mutex> lock(work.m);
                work.comp = std::move(comp);
                work.compDone = true;
            });
        }
        if (!char_editor::wardrobe_links_ready()) {
            if (const std::string missing = char_editor::want_wardrobe_links(nullptr); !missing.empty()) {
                trouble = wide_text(missing);
                all[0].ticket = ++tickets, all[0].failed = true;
            }
            return;
        }
        std::lock_guard<std::mutex> lock(work->m);
        if (!work->compDone) return;
        ch::ClosetStore closet(ch::default_closet_file());
        std::string error;
        closet.load(error);
        const ch::ClosetLook* look = closet.find(who.look);
        const int race = look ? rp::rider_race(look->race) : -1, sex = look ? rp::rider_sex(look->gender) : -1;
        if (race < 0 || sex < 0 || !work->comp) {
            trouble = L"That saved look can not be read. Pick who walks again.";
            all[0].ticket = ++tickets, all[0].failed = true;
            return;
        }
        rp::RiderWish found;
        char_editor::closet_model(*look, *work->comp, found.manifest, found.look);
        found.manifest.name = "Walker";
        found.race = race, found.sex = sex;
        wish = std::move(found);
    }
    /// The mount under it, once that is here.
    Shown* mount_on() {
        Shown& s = all[static_cast<size_t>(ride)];
        return ride != Ride::Foot && s.there() && s.moves ? &s : nullptr;
    }
};

MapWinBody::MapWinBody(std::shared_ptr<Gw2Dat> dat, uint64_t archive, uint64_t gen) : d_(std::make_unique<Impl>()) {
    d_->work->dat = std::move(dat);
    d_->work->archive = archive;
    d_->work->gen = gen;
}
MapWinBody::~MapWinBody() { d_->work->stop = true; }

void MapWinBody::choose(const WalkWho& who, rn::WorldView& view) {
    if (who == d_->who) return;
    d_->who = who;
    d_->wish.reset();
    d_->trouble.clear();
    d_->waits = false;
    for (Impl::Shown& s : d_->all) s = {};
    for (auto& s : d_->next) s.reset();
    for (auto& n : d_->work->newest) n = 0;
    d_->steps.set(nullptr);
    d_->stepsComing.reset();
    d_->stepsAsked = d_->stepsCame = 0;
    view.show_steps({});
    view.clear_bodies(kOwnBodyTexture, d_->work->nextTexture);
}
const WalkWho& MapWinBody::who() const { return d_->who; }

bool MapWinBody::ready() const { return d_->who.kind != WalkWho::Kind::Nobody && d_->all[0].there(); }
bool MapWinBody::loading() const {
    if (d_->who.kind == WalkWho::Kind::Nobody) return false;
    if (!d_->all[0].there() && !d_->all[0].failed) return true;
    if (d_->all[0].there() && !d_->all[kWings].asked()) return true;
    const auto comes = [](const Impl::Shown& s) { return s.asked() && !s.there() && !s.failed; };
    return d_->waits || d_->steps_loading() || std::ranges::any_of(d_->all, comes) || std::ranges::any_of(d_->next, [&](const auto& s) { return s && comes(*s); });
}
std::wstring MapWinBody::note() const {
    if (d_->who.kind == WalkWho::Kind::Nobody) return {};
    if (!d_->trouble.empty()) return d_->trouble;
    if (!d_->all[0].there()) return L"The body is loading.";
    const Impl::Shown& mount = d_->all[static_cast<size_t>(d_->ride)];
    if (!mount.there() && !mount.failed) return L"The mount is loading.";
    if (d_->ride != Ride::Foot && mount.other) return L"The skin you picked can not move here. This is the first one.";
    if (d_->glides > 0 && d_->all[kWings].other) return L"The glider you picked can not be shown. This is the first one.";
    return {};
}

void MapWinBody::lost() {
    for (Impl::Shown& s : d_->all) {
        s.gpu = -1, s.sent = 0;
        s.steps.set(nullptr);
        s.stepsComing.reset();
        s.stepsAre = Impl::Shown::Steps::NotAsked;
    }
    for (auto& s : d_->next)
        if (s) s->sent = 0;
    // Its textures went, too: they are read again.
    d_->steps.set(nullptr);
    d_->stepsComing.reset();
    d_->stepsAsked = d_->stepsCame = 0;
}

bool MapWinBody::tick(rn::WorldView& view, Ride ride) {
    Impl& d = *d_;
    std::vector<Loaded> came;
    std::vector<std::pair<uint64_t, std::shared_ptr<const RideStepSet>>> rides;
    {
        std::lock_guard<std::mutex> lock(d.work->m);
        came.swap(d.work->done);
        rides.swap(d.work->rideSteps);
        if (const uint64_t of = std::exchange(d.work->stepsOf, 0); of && of == d.stepsAsked) d.stepsCame = of, d.stepsComing = std::move(d.work->steps), d.stepsSent = 0;
    }
    for (auto& [ticket, set] : rides)
        for (Impl::Shown& s : d.all)
            if (s.ticket == ticket && s.stepsAre == Impl::Shown::Steps::Asked) s.stepsComing = std::move(set), s.stepsSent = 0, s.stepsAre = Impl::Shown::Steps::Came;
    bool changed = false;
    for (Loaded& l : came) {
        const bool instead = d.next[l.what] && d.next[l.what]->ticket == l.ticket;
        if (!instead && d.all[l.what].ticket != l.ticket) continue;
        Impl::Shown& s = instead ? *d.next[l.what] : d.all[l.what];
        if (!l.figure) {
            s.failed = true;
            if (!instead && l.what != kWings) d.trouble = (l.what == 0 ? L"No body: " : L"No mount to see: ") + wide_text(l.error) + L".";
            changed = true;
            continue;
        }
        if (l.what == 0) d.tall = height_of(l.figure->bones);
        s.figure = l.figure, s.hangs = l.hangs, s.clip = l.clip, s.other = l.other;
        if (l.what != kWings) {
            set_feet(s.feet, *l.figure);
            s.moves = std::make_unique<rp::TravelFigure>(l.figure->moves.setup);
            s.mixer.begin(l.figure->moves.clips);
        }
        if (l.rider) s.rider = std::make_unique<ex::RiderStage>(l.rider);
    }
    if (d.who.kind == WalkWho::Kind::Nobody) return changed;
    if (d.who.kind == WalkWho::Kind::Look && !d.wish && !d.all[0].asked()) d.find_look();
    if (!d.all[0].asked() && (d.who.kind == WalkWho::Kind::Plain || d.wish)) d.load(0, d.all[0], {}, {});
    d.waits = false;
    if (d.all[0].there()) {
        if (ride != Ride::Foot) d.want(static_cast<size_t>(ride));
        d.want(kWings);
        d.want_steps(view);
        if (ride != Ride::Foot) d.want_ride_steps(view, static_cast<size_t>(ride));
    }

    // To the card, a few textures at a time.
    for (size_t i = 0; i < 2 * kFigures; ++i) {
        const size_t what = i % kFigures;
        const bool instead = i >= kFigures;
        if (instead && !d.next[what]) continue;
        Impl::Shown& s = instead ? *d.next[what] : d.all[what];
        if (!s.figure || s.there() || s.failed) continue;
        ModelTextures some;
        for (; s.sent < s.figure->textures.size() && some.size() < kTexturesATick; ++s.sent) some.push_back(s.figure->textures[s.sent]);
        if (!some.empty()) {
            view.add_textures(some);
            return changed;
        }
        if (instead) d.change(view, what);
        else s.gpu = view.add_body(s.figure->body);
        if (d.all[what].gpu < 0) d.all[what].failed = true, d.trouble = L"No body: the graphics card did not take it.";
        if (what != 0 && what == static_cast<size_t>(ride)) d.want_ride_steps(view, what);
        return true;
    }
    return changed;
}

void MapWinBody::restart() {
    for (Impl::Shown& s : d_->all)
        if (s.moves) s.moves = std::make_unique<rp::TravelFigure>(s.figure->moves.setup);
    d_->glides = 0;
    d_->steps.clear();
    for (Impl::Shown& s : d_->all) s.steps.clear();
}

void MapWinBody::step(const w::Traveler& traveler, const w::TravelInput& in, float dt, const WalkGround& ground) {
    Impl& d = *d_;
    if (!d.all[0].there()) return;
    const w::TravelNow now = traveler.now();
    if (now.ride != d.ride) {   // on or off: each starts anew
        d.ride = now.ride;
        for (Impl::Shown* s : {&d.all[0], &d.all[static_cast<size_t>(now.ride)]})
            if (s->moves) s->moves = std::make_unique<rp::TravelFigure>(s->figure->moves.setup);
    }
    d.seconds += dt;
    d.unheard += dt;
    Impl::Shown* mount = d.mount_on();
    Impl::Shown& s = mount ? *mount : d.all[0];
    w::TravelNow does = now;
    if (!mount && now.ride != Ride::Foot) does.ride = Ride::Foot, does.doing = w::Doing::Standing;   // its mount is not here yet
    s.moves->step(does, in, mount ? traveler.mover() : nullptr, traveler.slope(), dt);
    d.heading = s.moves->facing() + s.moves->runner().yaw();
    d.pitch = s.moves->pitch(), d.roll = s.moves->roll();
    d.middle = now.grounded ? 0.0f : now.ride == Ride::Foot ? kMiddle : kMountMiddle;
    s.mixer.update(s.figure->bones, layers_of(s.moves->runner().layers()), 0, 0);
    // In the water, in the air and on a mount the feet are let go at once, as in the game.
    d.stand(s, placed(now.feet, d.heading, d.pitch, d.roll, d.middle), now.grounded && does.ride == now.ride, dt, ground);
    if (mount) d.all[0].feet.release_feet();
    if (s.rider) {
        ex::RiderHost host;
        host.bones = &s.figure->bones;
        host.pose = &s.pose;
        host.mix = &s.mixer;
        host.seconds = d.seconds;
        s.rider->step(host);
    }
    const bool glides = now.ride == Ride::Foot && now.doing == w::Doing::Gliding;
    d.glides = std::clamp(d.glides + (glides ? dt : -dt) * 5.0f, 0.0f, 1.0f);
    d.gliderTime += dt;
    d.leave_steps(traveler, !mount && now.ride == Ride::Foot, dt, ground);
    for (Impl::Shown& s : d.all)
        if (&s != mount) s.steps.rest(dt);
    if (mount) d.leave_ride_steps(*mount, traveler, dt, ground);
}

void MapWinBody::show(rn::WorldView& view, const w::Traveler& traveler, float shows) {
    Impl& d = *d_;
    const Impl::Shown& body = d.all[0];
    const Impl::Shown* mount = d.mount_on();
    if (!body.there() || shows <= 0 || !view.effects()) view.show_steps({});
    else view.show_steps(d.left_there());
    if (!body.there() || shows <= 0) return view.show_bodies({}, {});
    if (!(mount ? mount->mixer : body.mixer).on()) step(traveler, {}, 1 / 60.0f);   // another skin came since the last step
    if (!(mount ? mount->mixer : body.mixer).on()) return view.show_bodies({}, {});
    const w::TravelNow now = traveler.now();
    std::vector<rn::CineActorDraw> out;
    const gr::PoseXform at = placed(now.feet, d.heading, d.pitch, d.roll, d.middle);
    if (mount) {
        out.push_back(drawn(mount->gpu, at, mount->figure->bones, mount->pose, shows));
        out.back().hidden = hidden_parts(*mount->figure, mount->mixer.layers());
        if (mount->rider && !mount->rider->riders().empty()) {
            const ex::RiderStage::Rider& r = mount->rider->riders().front();
            out.push_back(drawn(body.gpu, after(at, r.at), body.figure->bones, r.pose, shows));
        }
    } else {
        out.push_back(drawn(body.gpu, at, body.figure->bones, body.pose, shows));
        out.back().hidden = hidden_parts(*body.figure, body.mixer.layers());
        const Impl::Shown& wings = d.all[kWings];
        const size_t bone = wings.there() && d.glides > 0 ? wings_bone(body.figure->bones, wings.hangs) : body.pose.size();
        if (bone < body.pose.size()) {
            const std::vector<gr::Anim>& clips = *wings.figure->moves.clips;
            const gr::Anim* clip = wings.clip >= 0 && static_cast<size_t>(wings.clip) < clips.size() ? &clips[static_cast<size_t>(wings.clip)] : nullptr;
            std::vector<gr::PoseXform> pose;
            gr::composePose(wings.figure->bones, clip, clip && clip->duration > 0 ? std::fmod(d.gliderTime, clip->duration) : 0.0f, pose);
            const gr::PoseXform hung = ex::seat_pose({}, &body.pose[bone], nullptr);
            out.push_back(drawn(wings.gpu, after(at, hung), wings.figure->bones, pose, shows * d.glides));
        }
    }
    rn::WorldRoundShadow shadow;
    const float high = std::max(traveler.walker().height(), 0.0f);
    if (high < kShadowHigh && now.place != w::MountPlace::UnderWater && now.place != w::MountPlace::OnWater) {
        for (int k = 0; k < 3; ++k) shadow.at[k] = now.feet[k];
        shadow.at[2] += high;
        shadow.radius = now.ride == Ride::Foot ? kShadow : kMountShadow;
        shadow.strength = kShadowDark * shows * (1 - high / kShadowHigh);
    }
    view.show_bodies(std::move(out), shadow);
}

void MapWinBody::hear(bool on, const w::Traveler& traveler, const WalkGround& ground, const float ear[3]) {
    Impl& d = *d_;
    const float dt = std::exchange(d.unheard, 0.0f);
    Impl::Shown* mount = d.mount_on();
    Impl::Shown* s = mount ? mount : &d.all[0];
    for (Impl::Shown& other : d.all)
        if (!on || &other != s) other.sounds.reset();
    if (!on || !s->there() || !s->figure->script || dt <= 0) return;
    if (!s->sounds) {
        ModelSounds::Env env;
        env.open = [path = d.work->dat->file_info.file_path] { return shell::audio_dat_source(path); };
        env.tpl = castlemist::tpl::get_or_auto_load();
        env.play = [](castlemist::snd::Pcm&& pcm) { castlemist::snd::play_voice(std::move(pcm)); };
        s->sounds = std::make_unique<ModelSounds>(std::move(env), s->figure->script, std::vector<uint64_t>{}, s->figure->who);
        s->hearing = {};
    }
    const w::TravelNow now = traveler.now();
    if (now.grounded) {
        const ex::StepGround wet = wet_ground(ex::StepGround::Other, traveler.walker().depth(), d.tall);
        s->sounds->set_ground(wet == ex::StepGround::Water    ? "wtr"
                              : wet == ex::StepGround::Wading ? "wad"
                                                              : step_word(d.ground_at(now.feet, ground)));
    }
    const float away = std::hypot(now.feet[0] - ear[0], now.feet[1] - ear[1], now.feet[2] - ear[2]);
    s->sounds->set_volume(mapwin_piece_gain(away * static_cast<float>(w::kMetresPerMapUnit)));
    const shell::MoveHearing::Heard h = s->hearing.step(s->moves->runner(), dt);
    s->sounds->set_speed(h.speed, h.smooth);
    for (const char* cue : h.cues) s->sounds->cue(cue, {{"falltime", "", h.fall}});
    s->sounds->follow_mix(h.clip, h.time, h.duration, dt);
}

std::string MapWinBody::plays() const {
    const Impl::Shown* mount = d_->mount_on();
    const Impl::Shown& s = mount ? *mount : d_->all[0];
    if (!s.moves || s.moves->runner().layers().empty()) return {};
    const rp::MoveRunner& r = s.moves->runner();
    const auto most = std::ranges::max_element(r.layers(), {}, [](const rp::MoveLayer& l) { return l.additive ? 0.0f : l.weight; });
    return r.status().state + ": " + r.setup().clips[static_cast<size_t>(most->clip)].name;
}

std::string MapWinBody::stands() const {
    const rn::WorldFootsteps left = d_->left_there();
    size_t prints = 0;
    for (const auto& p : left.prints) prints += p.prints.size();
    const Impl::Shown* mount = d_->mount_on();
    const Impl::Shown& s = mount ? *mount : d_->all[0];
    char line[160];
    std::snprintf(line, sizeof line, "ground %s, %zu dust, %zu prints%s, hips %.1f", d_->groundNow.empty() ? "-" : d_->groundNow.c_str(), left.runs.size(),
                  prints, (mount ? mount->steps.on() : d_->steps.on()) ? "" : " (not read)", s.feet.hips());
    return line;
}

// ----------------------------------------- the pieces, for others on a map --

MapBodyReady map_body_ready(std::shared_ptr<Gw2Dat> dat, uint64_t gen, uint32_t& next_texture, const std::shared_ptr<ModelPreview>& model) {
    Work work;
    work.dat = std::move(dat), work.gen = gen, work.nextTexture = next_texture;
    Figure f;
    make_ready(work, f, model);
    next_texture = work.nextTexture;
    return {std::move(f.body), std::move(f.textures), std::move(f.bones)};
}
gr::PoseXform map_body_at(const float feet[3], float heading, float pitch, float roll) { return placed(feet, heading, pitch, roll, 0); }
rn::CineActorDraw map_body_drawn(int body, const gr::PoseXform& at, const std::vector<gr::PoseBone>& bones, const std::vector<gr::PoseXform>& pose) {
    return drawn(body, at, bones, pose, 1);
}
std::vector<gr::MixLayer> map_body_layers(const std::vector<rp::MoveLayer>& play) { return layers_of(play); }
std::vector<int> map_body_hidden(const rn::WorldBodyModel& body, const std::shared_ptr<const std::vector<ex::ClipVisTracks>>& clip_parts,
                                 const std::vector<gr::MixLayer>& layers) {
    Figure f;
    f.body = body, f.moves.clip_parts = clip_parts;
    return hidden_parts(f, layers);
}

}   // namespace castlemist::ui
