/// @file
/// @brief The `PRPS` chunk of a rig (castlemist/extract/rig_props.h).

#include "castlemist/extract/rig_props.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <string>

#include "castlemist/core/packfile.h"
#include "castlemist/native/gw2model.hpp"
#include "internal.h"

namespace castlemist::extract {
namespace {

uint64_t name(const char* n) { return castlemist::model::tokenizeBoneName(n); }

enum : uint32_t { kWhole = 0, kNumber = 1, kWord = 2 };

struct Value {
    uint32_t type = 0;
    uint64_t bits = 0;
    bool yes() const { return type == kWhole && static_cast<uint32_t>(bits) != 0; }
    uint64_t word() const { return type == kWord ? bits : 0; }
    float number(float without, float least, float most) const {
        const uint32_t low = static_cast<uint32_t>(bits);
        float v;
        std::memcpy(&v, &low, sizeof v);
        return type == kNumber && std::isfinite(v) && v >= least && v <= most ? v : without;
    }
};

} // namespace

RigProps read_rig_props(const std::vector<uint8_t>& modl) {
    namespace core = castlemist::core;
    RigProps out;
    if (!core::is_packfile(modl)) return out;
    core::PackfileReader r;
    size_t root = 0, end = 0;
    for (const core::PackfileChunk& c : core::chunks(modl))
        if (std::strcmp(c.name, "PRPS") == 0) {
            end = std::min(modl.size(), c.offset + 8 + static_cast<size_t>(c.size));
            break;
        }
    if (!end || !core::open_chunk(modl, "PRPS", r, root)) return out;
    // The chunk opens with a number and a pointer to an older list, both empty in every rig.
    const size_t pointer = static_cast<size_t>(r.pointer_size()), list = root + 4 + pointer;
    const size_t each = 28 + pointer;
    if (list + r.array_ptr_size() > end) return out;
    size_t first = 0;
    const uint32_t count = r.array(list, first);
    if (!count || first < root || first > end || count > (end - first) / each) return out;
    std::map<uint64_t, Value> values;
    for (uint32_t i = 0; i < count; ++i) {
        const size_t at = first + i * each;
        values.try_emplace(r.bytes().u64(at), Value{r.u32(at + 8), r.bytes().u64(at + 20)});
    }
    const auto value = [&](const std::string& n) {
        const auto it = values.find(name(n.c_str()));
        return it == values.end() ? Value{~0u, 0} : it->second;
    };
    out.found = true;
    out.foot_ik = value("footik").yes();
    for (int i = 0; i < 4; ++i) {
        out.feet[i] = value("footikee0" + std::to_string(i + 1)).word();
        out.hinges[i] = value("footikax0" + std::to_string(i + 1)).word();
    }
    out.chain_group = value("ikchaingroup").word();
    out.chains = value("ikenabled").type != kWhole || value("ikenabled").yes();
    out.tilts = value("torient").yes();
    out.tilt_ahead = value("torientfw").number(10, 0, 180);
    out.tilt_back = value("torientbk").number(10, 0, 180);
    out.tilt_side = value("torientsd").number(10, 0, 180);
    out.master_scale = value("masterscale").number(1, 0.001f, 1000);
    return out;
}

RigProps read_rig_props(Gw2Dat& dat, uint32_t file_id) {
    try {
        return file_id ? read_rig_props(load_modl_bytes_by_fileid(dat, file_id)) : RigProps{};
    } catch (const std::exception&) {
        return {};
    }
}

} // namespace castlemist::extract
