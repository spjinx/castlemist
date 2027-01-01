/// @file
/// @brief Reads how a mount moves out of the content packs: packages (type 304), their
///        settings (305) and modifiers (303), as castlemist/world/mover.h runs them.
///
/// Where each value lies: docs/research/gw2-movement-numbers.md, section 5.

#pragma once

#include "castlemist/format/cntc_pack.h"
#include "castlemist/world/mover.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::ripper {

/// Where something lies: its pack's place in file order, and its offset in the content.
using PackPlace = std::pair<uint32_t, uint32_t>;

/// The bytes of the movement objects, kept from pack to pack, and the pointers in them.
class MountPackages {
public:
    /// Keeps @p object when it is of one of the three types. @p target says where a pointer leads.
    template <class Target>
    void keep(const cntc::Pack& pack, uint32_t pack_index, const cntc::Object& object, Target target) {
        if (object.type < kModifier || object.type > kSettings) return;
        Part p;
        p.bytes.assign(pack.content.begin() + object.begin, pack.content.begin() + object.end);
        p.name = object.code_name;
        for (const cntc::Ref& r : object.refs) p.pointers[r.field] = target(r);
        parts_.emplace(PackPlace{pack_index, object.begin}, std::move(p));
        if (object.type == kPackage) packages_.push_back({pack_index, object.begin});
        if (object.type == kModifier) modifiers_.push_back({pack_index, object.begin});
    }
    /// The package at @p at; nullopt when it does not hold together.
    std::optional<castlemist::world::MountPackage> read(PackPlace at) const;
    const std::vector<PackPlace>& packages() const { return packages_; }
    /// The code name of the modifier at @p at; empty when there is none.
    std::string modifier_name(PackPlace at) const {
        const auto p = parts_.find(at);
        return p != parts_.end() && std::find(modifiers_.begin(), modifiers_.end(), at) != modifiers_.end() ? p->second.name : std::string();
    }
    /// Every modifier that can be read, by its code name.
    std::map<std::string, castlemist::world::MountModifier> all_modifiers() const;

private:
    static constexpr uint32_t kModifier = 303, kPackage = 304, kSettings = 305;
    struct Part {
        std::vector<uint8_t> bytes;
        std::string name;
        std::map<uint32_t, PackPlace> pointers;   // by the field's place in the part
    };
    struct Bad {};
    const Part& part(PackPlace at, uint32_t& offset) const;
    std::optional<PackPlace> follow(PackPlace at) const;
    PackPlace must(PackPlace at) const;
    template <class T> T get(PackPlace at) const {
        uint32_t offset = 0;
        const Part& p = part(at, offset);
        if (p.bytes.size() < offset + sizeof(T)) throw Bad{};
        T v;
        std::memcpy(&v, p.bytes.data() + offset, sizeof v);
        return v;
    }
    castlemist::world::MountSettings settings(PackPlace at) const;
    castlemist::world::MountModifier modifier(PackPlace at) const;
    std::vector<castlemist::world::MountCurve> curves(PackPlace list) const;
    std::vector<castlemist::world::MountModifier> modifiers(PackPlace list) const;
    castlemist::world::MountCondition condition(PackPlace at, bool whole, int depth) const;

    std::map<PackPlace, Part> parts_;
    std::vector<PackPlace> packages_, modifiers_;
};

}  // namespace castlemist::ripper
