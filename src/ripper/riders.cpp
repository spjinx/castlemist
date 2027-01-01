/// @file
/// @brief Seats, skins and rider clips from the archive (castlemist/ripper/riders.h).

#include "castlemist/ripper/riders.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/thumbnail.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

#include <nlohmann/json.hpp>

namespace castlemist::ripper {

namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace nd = castlemist::cntc;

namespace {

constexpr uint32_t kTree = 101, kMount = 298, kMountSkin = 302;
constexpr uint32_t kSeatSize = 0xE0, kSeatChangeSize = 0xE8;
constexpr uint32_t kMaxPacks = 256, kMaxList = 64;
const char* const kRaces[kRiderRaces] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
const char* const kSexes[2] = {"Male", "Female"};

/// An object by where it lies: its pack's place in file order, and its offset.
using Place = std::pair<uint32_t, uint32_t>;
constexpr Place kNowhere{~0u, 0};

/// One pack's content, its pointers found by where they are stored.
struct Reader {
    const nd::Pack& pack;
    uint32_t number, anchor;

    template <typename T>
    T get(size_t at) const {
        T v{};
        if (at + sizeof v <= pack.content.size()) std::memcpy(&v, pack.content.data() + at, sizeof v);
        return v;
    }
    /// The object that holds the byte @p at.
    const nd::Object* holder(uint32_t at) const {
        auto it = std::upper_bound(pack.objects.begin(), pack.objects.end(), at,
                                   [](uint32_t a, const nd::Object& o) { return a < o.begin; });
        while (it != pack.objects.begin()) {
            --it;
            if (at < it->end) return &*it;
            if (at - it->begin > 0x100000) break;
        }
        return nullptr;
    }
    Place pointer(uint32_t at) const {
        const nd::Object* o = holder(at);
        if (o)
            for (const nd::Ref& r : o->refs)
                if (o->begin + r.field == at) return {r.external ? anchor + r.target_file_index : number, r.target_offset};
        return kNowhere;
    }
    /// The file reference stored at @p at, by its number; -1 = none.
    int64_t file(uint32_t at) const {
        const nd::Object* o = holder(at);
        if (o)
            for (const auto& [field, index] : o->files)
                if (o->begin + field == at) return index;
        return -1;
    }
    /// A list's first element and how many there are (0 when it lies in another pack).
    std::pair<uint32_t, uint32_t> list(uint32_t at) const {
        const Place p = pointer(at);
        const uint32_t n = get<uint32_t>(at + 8);
        if (p.first != number || n > kMaxList) return {0, 0};
        return {p.second, n};
    }
};

/// A seat as stored, its two trees still places.
struct RawSeat {
    RiderSeat seat;
    Place rider = kNowhere, host = kNowhere;
};
struct RawMount {
    RiderMount mount;
    std::vector<RawSeat> seats;
    std::vector<std::array<uint32_t, 3>> files;   ///< race, sex, file reference
};
struct SeatChange {
    uint32_t seat = 0, mask = 0;
    RawSeat with;
};
struct RawSkin {
    uint32_t file = 0;
    Place mount = kNowhere;
    std::vector<SeatChange> changes;
};

RawSeat read_seat(const Reader& r, uint32_t at) {
    RawSeat s;
    s.seat.rider_bone = r.get<uint64_t>(at + 8);
    s.seat.host_bone = r.get<uint64_t>(at + 0x10);
    s.seat.flags = r.get<uint32_t>(at + 0x60);
    s.rider = r.pointer(at + 0x68);
    s.host = r.pointer(at + 0x70);
    for (uint32_t k = 0; k < 3; ++k) {
        s.seat.offset[k] = r.get<float>(at + 0xB8 + 4 * k);
        s.seat.turn[k] = r.get<float>(at + 0xC4 + 4 * k);
    }
    const auto [first, n] = r.list(at + 0xD0);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t e = first + 0x20 * i;
        SeatForBody b;
        b.race = r.get<uint32_t>(e);
        b.sex = r.get<uint32_t>(e + 4);
        for (uint32_t k = 0; k < 3; ++k) {
            b.offset[k] = r.get<float>(e + 8 + 4 * k);
            b.turn[k] = r.get<float>(e + 20 + 4 * k);
        }
        s.seat.bodies.push_back(b);
    }
    return s;
}

RawMount read_mount(const Reader& r, uint32_t at) {
    RawMount m;
    m.mount.flags = r.get<uint32_t>(at + 0x48);
    m.mount.type = r.get<uint32_t>(at + 0x60);
    const auto [seats, n] = r.list(at + 0x28);
    for (uint32_t i = 0; i < n; ++i) m.seats.push_back(read_seat(r, seats + kSeatSize * i));
    const auto [bodies, count] = r.list(at + 0x90);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t e = bodies + 0x18 * i;
        const uint32_t race = r.get<uint32_t>(e), sex = r.get<uint32_t>(e + 4);
        const auto [files, many] = r.list(e + 8);
        for (uint32_t f = 0; f < many; ++f)
            for (uint32_t step = 0; step < 8; step += 4)   // a file reference takes 8 bytes
                if (const int64_t index = r.file(files + 8 * f + step); index >= 0) {
                    m.files.push_back({race, sex, static_cast<uint32_t>(index)});
                    break;
                }
    }
    return m;
}

/// The first clip a tree plays: its steps 0 and 1 name one.
uint64_t first_clip(const Reader& r, uint32_t at) {
    const auto [steps, n] = r.list(at + 40);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t e = steps + 32 * i;
        if (r.get<uint32_t>(e + 16) > 1) continue;
        const Place data = r.pointer(e + 24);
        if (data.first == r.number)
            if (const uint64_t token = r.get<uint64_t>(data.second)) return token;
    }
    return 0;
}

void change(RawSeat& s, const SeatChange& c) {
    if (c.mask & 1) s.seat.rider_bone = c.with.seat.rider_bone;
    if (c.mask & 2) s.seat.host_bone = c.with.seat.host_bone;
    if (c.mask & 4) s.seat.flags = c.with.seat.flags;
    if (c.mask & 0x80) s.rider = c.with.rider;
    if (c.mask & 0x100) s.host = c.with.host;
    if (c.mask & 0x4000) std::copy(std::begin(c.with.seat.offset), std::end(c.with.seat.offset), s.seat.offset);
    if (c.mask & 0x8000) std::copy(std::begin(c.with.seat.turn), std::end(c.with.seat.turn), s.seat.turn);
    if (c.mask & 0x80000) s.seat.bodies = c.with.seat.bodies;
}

int index_of(const char* const* names, int n, const std::string& name) {
    for (int i = 0; i < n; ++i)
        if (name == names[i]) return i;
    return -1;
}

}  // namespace

const char* rider_race_name(int race) { return race >= 0 && race < kRiderRaces ? kRaces[race] : ""; }
const char* rider_sex_name(int sex) { return sex == 0 || sex == 1 ? kSexes[sex] : ""; }
int rider_race(const std::string& name) { return index_of(kRaces, kRiderRaces, name); }
int rider_sex(const std::string& name) { return index_of(kSexes, 2, name); }

bool RiderSeat::with_mount() const { return clip == 0 ? (flags & kSeatByName) != 0 : cm::labelName64(clip).rfind("umm", 0) == 0; }

std::vector<size_t> RiderMount::people() const {
    static const uint64_t cargo = cm::tokenizeBoneName("cargo"), wisp = cm::tokenizeBoneName("wisp");
    std::vector<size_t> out;
    for (size_t i = 0; i < seats.size(); ++i)
        if ((seats[i].clip || seats[i].with_mount()) && seats[i].host_bone && seats[i].host_bone != cargo && seats[i].host_bone != wisp) out.push_back(i);
    return out;
}

ex::SeatPose RiderMount::pose(size_t seat, int race, int sex) const {
    ex::SeatPose out;
    if (seat >= seats.size()) return out;
    const RiderSeat& s = seats[seat];
    out.host_bone = s.host_bone;
    out.rider_bone = s.rider_bone;
    std::copy(std::begin(s.offset), std::end(s.offset), out.offset);
    std::copy(std::begin(s.turn), std::end(s.turn), out.turn);
    for (const SeatForBody& b : s.bodies)
        if (static_cast<int>(b.race) == race && static_cast<int>(b.sex) == sex) {
            std::copy(std::begin(b.offset), std::end(b.offset), out.body_offset);
            std::copy(std::begin(b.turn), std::end(b.turn), out.body_turn);
            break;
        }
    return out;
}

const RiderMount* RiderLibrary::of(uint32_t model_file) const {
    const auto it = by_model.find(model_file);
    return it == by_model.end() ? nullptr : it->second.get();
}

std::shared_ptr<const RiderLibrary> read_rider_library(const ex::AnimReadFile& read, const std::function<bool()>& stop) {
    std::map<Place, RawMount> mounts;
    std::map<Place, uint64_t> trees;
    std::vector<RawSkin> skins;
    std::vector<uint32_t> file_refs;
    uint32_t anchor = 0;   // external refs count from the pack with the file table
    uint32_t packs = 0;
    for (; packs < kMaxPacks; ++packs) {
        if (stop && stop()) return nullptr;
        const uint32_t file = castlemist::cschema::CONTENT_ROOT_FILE_ID + packs;
        const std::vector<uint8_t> bytes = read(file);
        const std::optional<nd::Pack> pack = bytes.empty() ? std::nullopt : nd::parse_pack(bytes, 0, file);
        if (!pack) break;
        if (file_refs.empty() && !pack->file_refs.empty()) {
            file_refs = pack->file_refs;
            anchor = packs;
        }
        const Reader r{*pack, packs, anchor};
        for (const nd::Object& o : pack->objects) {
            if (o.type == kTree) {
                if (const uint64_t t = first_clip(r, o.begin)) trees[{packs, o.begin}] = t;
            } else if (o.type == kMount) {
                mounts.emplace(Place{packs, o.begin}, read_mount(r, o.begin));
            } else if (o.type == kMountSkin) {
                const int64_t model = r.file(o.begin + 0x40);
                if (model < 0) continue;
                RawSkin s;
                s.file = static_cast<uint32_t>(model);
                s.mount = r.pointer(o.begin + 0x30);
                const auto [first, n] = r.list(o.begin + 0xE8);
                for (uint32_t i = 0; i < n; ++i) {
                    const uint32_t e = first + kSeatChangeSize * i;
                    s.changes.push_back({r.get<uint32_t>(e + 0xE0), r.get<uint32_t>(e + 0xE4), read_seat(r, e)});
                }
                skins.push_back(std::move(s));
            }
        }
    }
    if (!packs) return nullptr;

    const auto file_of = [&](uint32_t index) { return index < file_refs.size() ? file_refs[index] : 0u; };
    const auto finish = [&](RawMount raw) {
        for (RawSeat& s : raw.seats) {
            const auto clip = [&](const Place& p) {
                const auto it = trees.find(p);
                return it == trees.end() ? uint64_t{0} : it->second;
            };
            s.seat.clip = clip(s.rider);
            s.seat.host_clip = clip(s.host);
            raw.mount.seats.push_back(std::move(s.seat));
        }
        for (const auto& [race, sex, index] : raw.files)
            if (race < static_cast<uint32_t>(kRiderRaces) && sex < 2)
                if (const uint32_t file = file_of(index)) raw.mount.files[race][sex].push_back(file);
        return std::make_shared<const RiderMount>(std::move(raw.mount));
    };
    std::map<Place, std::shared_ptr<const RiderMount>> plain;
    auto out = std::make_shared<RiderLibrary>();
    for (const RawSkin& s : skins) {
        const uint32_t model = file_of(s.file);
        const auto m = mounts.find(s.mount);
        if (!model || m == mounts.end() || m->second.seats.empty()) continue;
        std::shared_ptr<const RiderMount> made;
        if (s.changes.empty()) {
            auto& kept = plain[s.mount];
            if (!kept) kept = finish(m->second);
            made = kept;
        } else {
            RawMount changed = m->second;
            for (const SeatChange& c : s.changes)
                if (c.seat < changed.seats.size()) change(changed.seats[c.seat], c);
            made = finish(std::move(changed));
        }
        // A model that several things use: the usual mount of its type before another one with its
        // body (one of the beetle's has the raptor's clips), a mount before anything else, then the first.
        const auto rank = [](const RiderMount& r) { return r.type >= kNotAMount ? 0 : r.flags & kUsualMount ? 2 : 1; };
        auto& slot = out->by_model[model];
        if (!slot || rank(*made) > rank(*slot)) slot = std::move(made);
    }
    return out;
}

bool may_have_seat(const std::vector<std::string>& bones) {
    static const uint64_t seat = cm::tokenizeBoneName("MountA");
    return ex::seat_bone(bones, seat) >= 0;
}

std::vector<cm::AnimClip> read_rider_clips(const std::vector<uint32_t>& files, const nlohmann::json& tpl,
                                           const ex::AnimReadFile& read, const std::function<bool()>& stop) {
    std::vector<cm::AnimClip> out;
    std::set<uint64_t> have;
    for (const uint32_t file : files) {
        if (stop && stop()) return out;
        const std::vector<uint8_t> bytes = read(file);
        if (bytes.empty()) continue;
        std::vector<uint64_t> want;
        for (const ex::AnimClipInfo& c : ex::read_anim_file(bytes, tpl, false).clips)
            if (c.token && have.insert(c.token).second) want.push_back(c.token);
        if (want.empty()) continue;
        for (cm::AnimClip& clip : ex::fetch_anim_clips(bytes, tpl, read, want, stop).clips) out.push_back(std::move(clip));
    }
    return out;
}

RiderWish plain_rider(Gw2Dat& dat, int race, int sex) {
    RiderWish w;
    w.race = race;
    w.sex = sex;
    w.manifest.name = "Rider";
    w.manifest.race = rider_race_name(race);
    w.manifest.gender = rider_sex_name(sex);
    apply_first_colours(w.look, w.manifest.race, w.manifest.gender);
    if (const auto comp = load_composite(dat))
        if (const auto* r = comp->race(w.manifest.race + w.manifest.gender))
            for (size_t i = 0; i < r->hair_styles.size(); ++i)
                if (cm::labelName64(r->hair_styles[i]).rfind("bald", 0) != 0) {
                    w.look.hair = static_cast<int>(i);
                    break;
                }
    return w;
}

std::shared_ptr<const ex::RiderScene> make_rider_scene(const RiderMount& mount, const std::vector<size_t>& seats,
                                                       const RiderWish& wish, const std::string& dat_path, std::string& error,
                                                       const std::atomic<bool>* cancel, std::vector<ex::HostClipName> host_names) {
    error.clear();
    if (wish.race < 0 || wish.race >= kRiderRaces || wish.sex < 0 || wish.sex > 1) {
        error = "no such race";
        return nullptr;
    }
    AssemblyOptions look = wish.look;
    look.cancel = cancel;
    look.weapons = WeaponPlacement::None;
    look.keep_covered_body = true;   // under armor the body stays, hidden by UV discard
    look.game_materials = true;
    look.metres = look.vrchat = look.research = false;
    look.animations = true;
    look.clip_select.clear();
    look.clip_prefixes.clear();
    look.only_clips.clear();
    look.clip_files = mount.files[static_cast<size_t>(wish.race)][static_cast<size_t>(wish.sex)];
    for (const size_t s : seats)
        if (s < mount.seats.size() && !mount.seats[s].with_mount() && mount.seats[s].clip) look.only_clips.push_back(mount.seats[s].clip);
    character::CharacterManifest manifest = wish.manifest;
    std::erase_if(manifest.pieces, [](const character::ManifestPiece& p) { return p.slot.starts_with("Weapon"); });

    auto body = std::make_shared<ModelPreview>();
    const AssemblyReport report = assemble_character_model(manifest, dat_path, *body, look);
    if (!report.ok) {
        error = report.error.empty() ? "the rider could not be put together" : report.error;
        return nullptr;
    }
    glow_into_diffuse(*body);
    {   // how big they are: the view of a small chair goes back to fit them
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (const auto& m : body->meshes)
            for (const auto& v : m.vertices) {
                const float p[3] = {v.px, v.py, v.pz};
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
            }
        float square = 0.0f;
        for (int k = 0; k < 3 && hi[0] >= lo[0]; ++k) {
            body->center[k] = (lo[k] + hi[k]) * 0.5f;
            square += (hi[k] - lo[k]) * (hi[k] - lo[k]) * 0.25f;
        }
        if (square > 0.0f) body->radius = std::sqrt(square);
    }
    // Only the body: what glows and falls off it stays out of a view of the mount.
    body->clouds.clear();
    body->emitters.clear();
    body->effectLights.clear();
    body->lightning.clear();
    body->streaks.clear();
    body->streakAnchors.clear();
    body->obstacles.clear();

    auto out = std::make_shared<ex::RiderScene>();
    out->host_names = std::move(host_names);
    for (size_t i = 0; i < body->animClips.size(); ++i) out->clip_names.push_back(ex::clip_name_token(*body, i));
    const auto clip_of = [&](uint64_t token) {
        const auto it = std::find(out->clip_names.begin(), out->clip_names.end(), token);
        return it == out->clip_names.end() ? -1 : static_cast<int>(it - out->clip_names.begin());
    };
    if (rider_race("Sylvari") == wish.race) {
        const std::array<float, 4> glow = shader_glow(look);
        std::copy(glow.begin(), glow.end(), out->glow);
    }
    out->rest = clip_of(cm::tokenizeBoneName("ummidle"));
    for (const size_t s : seats) {
        if (s >= mount.seats.size()) continue;
        ex::RiderPlace p;
        p.seat = mount.pose(s, wish.race, wish.sex);
        if (!mount.seats[s].with_mount()) p.own_clip = clip_of(mount.seats[s].clip);
        out->places.push_back(p);
    }
    out->body = std::move(body);
    return out;
}

}  // namespace castlemist::ripper
