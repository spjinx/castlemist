#include "castlemist/native/dxbc_slice.hpp"

namespace castlemist::dxbc {

TextureDiscard textureDiscard(const Program& p) {
    if (!p.complete) return TextureDiscard::Unknown;
    if (!legacyHasDiscard(p)) return TextureDiscard::None;

    const Slice slice(p);
    if (!slice.unhandled.empty() || slice.hasLoop || slice.hasSwitch)
        return TextureDiscard::Unknown;

    // Walk the actual inputs to the discard, including the coordinates of a
    // texture read. The t12 engine stipple can use a material-derived value too.
    auto trace = [&](auto&& self, int id, std::vector<bool>& seen, bool& material, bool& unknown) -> void {
        if (id < 0) { unknown = true; return; }
        if (seen[size_t(id)]) return;
        seen[size_t(id)] = true;
        const Node& node = slice.nodes[size_t(id)];
        if (node.kind == NodeKind::Tex && node.a < 12) material = true;
        if (node.approximate || node.kind == NodeKind::Undef || node.kind == NodeKind::Other ||
            node.kind == NodeKind::IdxTemp) unknown = true;
        for (int kid : node.kids) self(self, kid, seen, material, unknown);
        for (int coord : node.coords) self(self, coord, seen, material, unknown);
    };

    bool unresolved = false;
    for (const auto& discard : slice.discards) {
        std::vector<bool> seen(slice.nodes.size());
        bool material = false, unknown = false;
        trace(trace, discard.cond, seen, material, unknown);
        for (int guard : discard.guards) trace(trace, guard, seen, material, unknown);
        if (material && !unknown) return TextureDiscard::MaterialTexture;
        unresolved |= unknown;
    }
    return unresolved ? TextureDiscard::Unknown : TextureDiscard::None;
}

} // namespace castlemist::dxbc
