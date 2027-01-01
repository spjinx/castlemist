/// @file
/// @brief The game's aim and leg settings (castlemist/extract/aim_ik.h).

#include "castlemist/extract/aim_ik.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <utility>

#include "castlemist/core/packfile.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::extract {
namespace {

namespace core = castlemist::core;

/// The one anic file's id. Its place in the archive moves with updates, its id has not.
constexpr uint32_t kAnicFile = 184788;

/// A chunk's tables, each checked against the chunk's own end.
struct Tables {
    const core::PackfileReader& r;
    size_t lo, hi;
    bool bad = false;

    /// The first element of the table at @p at, its count in @p n; both 0 for an empty one.
    size_t table(size_t at, size_t size, uint32_t& n) {
        n = 0;
        if (!fits(at, 1, r.array_ptr_size())) return 0;
        size_t first = 0;
        const uint32_t count = r.array(at, first);
        if (!count) return 0;
        if (r.deref(at + 4) == 0 || !fits(first, count, size)) {
            bad = true;
            return 0;
        }
        n = count;
        return first;
    }
    bool fits(size_t at, size_t count, size_t size) {
        const bool ok = at >= lo && at <= hi && count <= (hi - at) / size;
        if (!ok) bad = true;
        return ok;
    }
    /// A number between @p least and @p most.
    float number(size_t at, float least, float most) {
        const float v = r.f32(at);
        if (!std::isfinite(v) || v < least || v > most) bad = true;
        return v;
    }
    std::vector<uint64_t> tokens(size_t at) {
        std::vector<uint64_t> out;
        uint32_t n = 0;
        const size_t first = table(at, 8, n);
        for (uint32_t i = 0; i < n; ++i) out.push_back(r.bytes().u64(first + size_t(i) * 8));
        return out;
    }
};

constexpr float kHalfTurn = 3.1416f, kAnything = 1e6f;

} // namespace

const AimConfig* AimIkDoc::find(uint64_t name) const {
    const auto it = std::find_if(aims.begin(), aims.end(), [&](const AimConfig& c) { return c.name == name; });
    return it == aims.end() ? nullptr : &*it;
}

AimIkDoc read_aim_ik(const std::vector<uint8_t>& anic) {
    AimIkDoc out;
    if (!core::is_packfile(anic, "anic")) {
        out.error = "Not an anic file.";
        return out;
    }
    core::PackfileReader r;
    size_t root = 0, end = 0;
    int version = -1;
    for (const core::PackfileChunk& c : core::chunks(anic)) {
        if (std::string(c.name) != "cnfg") continue;
        version = c.version;
        end = std::min(anic.size(), c.offset + 8 + size_t(c.size));
        break;
    }
    if (version < 0 || !core::open_chunk(anic, "cnfg", r, root)) {
        out.error = "This file has no aim settings (no cnfg chunk).";
        return out;
    }
    if (version != 0) {
        out.error = "Aim settings of version " + std::to_string(version) + " are not known.";
        return out;
    }
    Tables t{r, root, end};
    const size_t ap = r.array_ptr_size(), pp = size_t(r.pointer_size());
    const auto broken = [&](const char* what) {
        out = {};
        out.error = std::string("The ") + what + " did not read: a table or a value is out of range.";
        return out;
    };
    if (!t.fits(root, 2, ap)) return broken("aim settings");

    const size_t aim_size = 32 + 16 + 2 * ap + 1, bone_size = 20;
    uint32_t n = 0;
    size_t first = t.table(root, aim_size, n);
    for (uint32_t i = 0; i < n && !t.bad; ++i) {
        const size_t e = first + i * aim_size;
        AimConfig c;
        c.name = r.bytes().u64(e);
        c.eye = r.bytes().u64(e + 8);
        c.sight = r.bytes().u64(e + 16);
        c.end = r.bytes().u64(e + 24);
        c.frustum_h = t.number(e + 32, 0, kHalfTurn);
        c.frustum_v = t.number(e + 36, 0, kHalfTurn);
        c.frustum_length = t.number(e + 40, 0, kAnything);
        c.target_velocity = t.number(e + 44, 0, kAnything);
        uint32_t nb = 0;
        const size_t bones = t.table(e + 48, bone_size, nb);
        for (uint32_t k = 0; k < nb && !t.bad; ++k) {
            const size_t b = bones + k * bone_size;
            c.bones.push_back({r.bytes().u64(b), t.number(b + 8, 0, kHalfTurn), t.number(b + 12, 0, 4), t.number(b + 16, 0, 4)});
        }
        c.targets = t.tokens(e + 48 + ap);
        c.flags = r.u8(e + 48 + 2 * ap);
        out.aims.push_back(std::move(c));
    }
    if (t.bad) return broken("aim settings");

    const size_t group_size = 8 + ap, chain_size = 28 + ap + pp + 2;
    first = t.table(root + ap, group_size, n);
    for (uint32_t i = 0; i < n && !t.bad; ++i) {
        const size_t e = first + i * group_size;
        IkChainGroup g;
        g.name = r.bytes().u64(e);
        uint32_t nc = 0;
        const size_t chains = t.table(e + 8, chain_size, nc);
        for (uint32_t k = 0; k < nc && !t.bad; ++k) {
            const size_t c = chains + k * chain_size;
            IkChain leg;
            leg.name = r.bytes().u64(c);
            for (int q = 0; q < 3; ++q) leg.smooth[q] = t.number(c + 8 + 4 * size_t(q), -kAnything, kAnything);
            leg.hyper_start = t.number(c + 20, -kAnything, kAnything);
            leg.hyper_scale = t.number(c + 24, -kAnything, kAnything);
            leg.bones = t.tokens(c + 28);
            if (const size_t ray = r.deref(c + 28 + ap); ray && t.fits(ray, 1, 16)) {
                leg.ray = true;
                leg.ray_flags = r.u32(ray);
                for (int q = 0; q < 3; ++q) leg.ray_direction[q] = t.number(ray + 4 + 4 * size_t(q), -kAnything, kAnything);
            }
            leg.target_mode = r.u8(c + 28 + ap + pp);
            leg.type = r.u8(c + 28 + ap + pp + 1);
            g.chains.push_back(std::move(leg));
        }
        out.groups.push_back(std::move(g));
    }
    if (t.bad) return broken("leg settings");
    out.ok = true;
    return out;
}

std::vector<uint8_t> read_anic(Gw2Dat& dat) {
    std::vector<uint8_t> b = anim_file_reader(dat)(kAnicFile);
    return core::is_packfile(b, "anic") ? b : std::vector<uint8_t>{};
}

std::shared_ptr<const AimIkDoc> shared_aim_ik(Gw2Dat& dat) {
    static std::mutex lock;
    static std::pair<std::string, uint64_t> from;
    static std::shared_ptr<const AimIkDoc> kept;
    // The same file after a game update has another table of contents.
    const std::pair<std::string, uint64_t> now{dat.file_info.file_path, static_cast<uint64_t>(dat.mft_data_list.size())};
    std::lock_guard guard(lock);
    if (!kept || from != now) {
        kept = std::make_shared<const AimIkDoc>(read_aim_ik(read_anic(dat)));
        from = now;
    }
    return kept;
}

void read_aim_settings(ModelPreview& model, Gw2Dat& dat) {
    bool eye = false, sight = false;
    for (const ModelJoint& j : model.joints) {
        const uint64_t name = castlemist::model::tokenizeBoneName(j.name);
        eye |= name == castlemist::model::tokenizeBoneName("ikeye");
        sight |= name == castlemist::model::tokenizeBoneName("iksight");
    }
    if ((!eye || !sight) && !model.rigProps.chain_group) return;
    const std::shared_ptr<const AimIkDoc> doc = shared_aim_ik(dat);
    if (doc->ok) model.aimSettings = doc;
}

AimFit aim_fit(const AimConfig& config, const std::vector<uint64_t>& joints) {
    AimFit fit;
    const auto place = [&](uint64_t bone) {
        const auto it = bone ? std::find(joints.begin(), joints.end(), bone) : joints.end();
        if (it != joints.end()) return static_cast<int>(it - joints.begin());
        fit.missing.push_back(bone);
        return -1;
    };
    fit.eye = place(config.eye);
    fit.sight = place(config.sight);
    fit.end = place(config.end);
    for (const AimBone& b : config.bones) fit.bones.push_back(place(b.bone));
    return fit;
}

} // namespace castlemist::extract
