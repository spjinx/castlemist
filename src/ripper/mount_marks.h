/// @file
/// @brief Reads what the mounts leave behind out of the content packs: the lists by clip (type 100), those by the kind of
///        ground for effects (402) and prints (403), and the effects themselves (183).
///
/// Where each value lies: docs/research/gw2-engine-character-effects.md, "Animation listeners".

#pragma once

#include "castlemist/extract/ride_trail.h"
#include "castlemist/format/cntc_pack.h"

#include "mount_package.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::ripper {

/// A listener's own name: the first 16 bytes of the object, which the list of models has (AnimMachineModelRef::listeners).
using ListenerId = std::array<uint8_t, 16>;

/// What is kept of the packs as they go by, as MountPackages does it.
class MountMarks {
public:
    template <class Target>
    void keep(const cntc::Pack& pack, uint32_t pack_index, const cntc::Object& object, Target target) {
        const PackPlace at{pack_index, object.begin};
        if (object.type == kModifier) {
            names_.emplace(at, object.code_name);
            return;
        }
        if (object.type != kListener && object.type != kDust && object.type != kPrints && object.type != kEffect) return;
        Part p;
        // An effect has a long tail that says nothing here.
        const uint32_t end = object.type == kEffect ? std::min(object.end, object.begin + kEffectBytes) : object.end;
        p.bytes.assign(pack.content.begin() + object.begin, pack.content.begin() + end);
        p.type = object.type;
        for (const cntc::Ref& r : object.refs)
            if (r.field < kEffectBytes || object.type != kEffect) p.pointers[r.field] = target(r);
        for (const auto& [field, index] : object.files)
            if (field < kEffectBytes || object.type != kEffect) p.files[field] = index;
        if (object.type == kListener) listeners_.push_back(at);
        parts_.emplace(at, std::move(p));
    }
    /// Every list that does something a map can show. @p file_refs: the archive's table of files.
    std::map<ListenerId, std::shared_ptr<const extract::RideMarks>> all(const std::vector<uint32_t>& file_refs) const;

private:
    static constexpr uint32_t kListener = 100, kEffect = 183, kModifier = 303, kDust = 402, kPrints = 403;
    static constexpr uint32_t kEffectBytes = 0x180;
    struct Part {
        std::vector<uint8_t> bytes;
        uint32_t type = 0;
        std::map<uint32_t, PackPlace> pointers;   // by the field's place in the part
        std::map<uint32_t, uint32_t> files;       // the same: into the table of files
    };
    struct Reading;
    const Part* part(PackPlace at, uint32_t& offset) const;
    std::optional<PackPlace> follow(PackPlace at) const;
    template <class T> T get(PackPlace at) const {
        uint32_t offset = 0;
        T v{};
        const Part* p = part(at, offset);
        if (p && p->bytes.size() >= size_t{offset} + sizeof(T)) std::memcpy(&v, p->bytes.data() + offset, sizeof v);
        return v;
    }
    uint32_t file(PackPlace at, const std::vector<uint32_t>& file_refs) const;
    void line(PackPlace at, uint64_t clip, Reading& to) const;
    int effect(std::optional<PackPlace> at, Reading& to) const;
    int dust(std::optional<PackPlace> at, Reading& to) const;
    int prints(std::optional<PackPlace> at, Reading& to) const;

    std::map<PackPlace, Part> parts_;
    std::map<PackPlace, std::string> names_;      // of the modifiers
    std::vector<PackPlace> listeners_;
};

}  // namespace castlemist::ripper
