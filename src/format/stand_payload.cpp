#include "castlemist/format/stand_payload.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <vector>

namespace castlemist::look {
namespace {

std::string_view trimmed(std::string_view s) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

StandPayload unknown(const char* why) {
    StandPayload p;
    p.kind = StandKind::Unknown;
    p.problem = why;
    return p;
}

uint32_t u32_at(const std::vector<uint8_t>& b, size_t at) {
    return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}

StandPayload read_figure(std::string_view text) {
    constexpr const char* kDamaged = "The figure on this stand does not read.";
    std::array<std::string_view, 4> part{};
    size_t n = 0;
    for (std::string_view rest = text;; ++n) {
        if (n == part.size()) return unknown(kDamaged);
        const size_t cut = rest.find(';');
        part[n] = trimmed(rest.substr(0, cut));
        if (cut == std::string_view::npos) break;
        rest.remove_prefix(cut + 1);
    }
    if (n + 1 < 3) return unknown(kDamaged);   // the pose may be left out
    std::vector<uint8_t> look, skins, dyes;
    if (!decode_base64(part[0], look) || look.size() != kSavedLookBytes || !decode_base64(part[1], skins) ||
        skins.size() != kStandSlots.size() * 4 || !decode_base64(part[2], dyes) || dyes.size() != kStandSlots.size() * 8)
        return unknown(kDamaged);
    StandPayload p;
    p.kind = StandKind::Armor;
    std::copy(look.begin(), look.end(), p.look.bytes.begin());
    if (!p.look.usable()) return unknown("The figure on this stand is of a race Castlemist does not know.");
    for (size_t s = 0; s < kStandSlots.size(); ++s) {
        p.skins[s] = u32_at(skins, s * 4);
        for (size_t c = 0; c < 4; ++c) p.dyes[s][c] = static_cast<uint16_t>(dyes[(s * 4 + c) * 2] | dyes[(s * 4 + c) * 2 + 1] << 8);
    }
    // A name of the game's: up to 12 small letters or digits, more only from a damaged file.
    const bool name = part[3].size() <= 13 && std::all_of(part[3].begin(), part[3].end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    });
    if (name) p.pose = part[3];
    return p;
}

} // namespace

StandPayload read_stand_payload(int type, int version, std::string_view text) {
    StandPayload p;
    if (type == 1 || (type == 0 && !text.empty())) {
        p.kind = text.empty() ? StandKind::None : StandKind::Text;
        return p;
    }
    if (type == 0) return p;
    if (type != 2 && type != 3) return unknown("Castlemist does not know this kind of decoration text yet.");
    text = trimmed(text);
    if (text.empty()) return p;   // an empty stand
    if (version != 1) return unknown("This stand was saved by a newer game than Castlemist knows.");
    if (text.size() > kStandPayloadMaxText) return unknown("What is on this stand does not read.");
    if (type == 2) return read_figure(text);
    const auto [end, bad] = std::from_chars(text.data(), text.data() + text.size(), p.weapon);
    if (bad != std::errc{} || end != text.data() + text.size()) return unknown("The weapon on this display does not read.");
    p.kind = StandKind::Weapon;
    return p;
}

StandPose stand_pose(std::string_view pose) {
    static constexpr StandPose kPoses[] = {{"Salute", "StatueSalute", {-3, 0, -10}, true},
                                           {"Cheer", "StatueCheer", {-3, 5, -10}, true},
                                           {"Relax", "StatueRelax", {-5, 0, -10}, true},
                                           {"Attack", "StatueAttack", {-3, -5, -10}, true}};
    static constexpr std::string_view kNames[] = {"statuesalute", "statuecheer", "statuerelax", "statueattack"};
    if (pose.empty()) return kPoses[0];
    for (size_t i = 0; i < std::size(kNames); ++i)
        if (pose == kNames[i]) return kPoses[i];
    return {"Salute", "StatueSalute", {-8, 5, -10}, false};
}

} // namespace castlemist::look
