/// @file
/// @brief Professions of the game's content (castlemist/format/content_professions.h).

#include "castlemist/format/content_professions.h"

#include <algorithm>
#include <cstring>

namespace castlemist::cmap {
namespace {

constexpr uint32_t kSkill = 64, kTrait = 77, kProfession = 315, kTrack = 353, kSpecialization = kSpecializationType;
// A specialization's pictures. Checked 2026-12-22 against the web API: all 81 have their
// "icon" at 136 and "background" at 144; the 36 elite ones "profession_icon_big" at 176
// and "profession_icon" at 184.
constexpr uint32_t kIconField = 136, kBackgroundField = 144, kProfessionBigField = 176, kProfessionField = 184;

template <class T> void put(std::string& out, const T& v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); }
template <class T> bool take(std::span<const char>& in, T& v) {
    if (in.size() < sizeof v) return false;
    std::memcpy(&v, in.data(), sizeof v);
    in = in.subspan(sizeof v);
    return true;
}

} // namespace

uint16_t folder_professions(std::string_view folder) {
    uint16_t mask = 0;
    while (!folder.empty()) {
        const size_t dot = std::min(folder.find('.'), folder.size());
        for (size_t i = 0; i < kProfessions.size(); ++i)
            if (folder.substr(0, dot) == kProfessions[i]) mask |= static_cast<uint16_t>(1u << i);
        folder.remove_prefix(std::min(dot + 1, folder.size()));
    }
    return mask;
}

uint16_t ContentProfessions::of(uint32_t type, uint32_t id) const {
    const uint64_t key = static_cast<uint64_t>(type) << 32 | id;
    const auto it = std::lower_bound(rows_.begin(), rows_.end(), key, [](const Row& r, uint64_t k) { return r.key < k; });
    return it == rows_.end() || it->key != key ? 0 : it->mask;
}

ImageRole ContentProfessions::role(uint32_t file_id) const {
    const auto it = std::lower_bound(roles_.begin(), roles_.end(), file_id, [](const auto& r, uint32_t f) { return r.first < f; });
    return it == roles_.end() || it->first != file_id ? ImageRole::None : it->second;
}

// u32 objects, each {u64 key, u16 mask}, by key; u32 pictures, each {u32 fileId, u8 role}, by file.
void ContentProfessions::save(std::string& out) const {
    put(out, static_cast<uint32_t>(rows_.size()));
    for (const Row& r : rows_) {
        put(out, r.key);
        put(out, r.mask);
    }
    put(out, static_cast<uint32_t>(roles_.size()));
    for (const auto& [file, role] : roles_) {
        put(out, file);
        put(out, static_cast<uint8_t>(role));
    }
}

bool ContentProfessions::load(std::span<const char>& in) {
    ContentProfessions got;
    uint32_t n = 0;
    if (!take(in, n) || n > in.size() / 10) return false;
    for (uint32_t i = 0; i < n; ++i) {
        Row r{};
        if (!take(in, r.key) || !take(in, r.mask) || (!got.rows_.empty() && got.rows_.back().key >= r.key)) return false;
        got.rows_.push_back(r);
    }
    if (!take(in, n) || n > in.size() / 5) return false;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t file = 0;
        uint8_t role = 0;
        if (!take(in, file) || !take(in, role) || role > static_cast<uint8_t>(ImageRole::Background)) return false;
        if (!got.roles_.empty() && got.roles_.back().first >= file) return false;
        got.roles_.emplace_back(file, static_cast<ImageRole>(role));
    }
    *this = std::move(got);
    return true;
}

bool ProfessionScan::wants_pointers(uint32_t type) {
    return type == kProfession || type == kTrait || type == kTrack || type == kSpecialization;
}
bool ProfessionScan::wants(uint32_t type) { return type == kSkill || wants_pointers(type); }

void ProfessionScan::add(uint32_t pack, uint32_t offset, uint32_t type, uint32_t id, std::string_view folder_code,
                         const std::vector<Pointer>& pointers, const std::vector<std::pair<uint32_t, uint32_t>>& files) {
    const uint32_t node = static_cast<uint32_t>(nodes_.size());
    nodes_.push_back({static_cast<uint64_t>(pack) << 32 | offset, type, id});
    if (type == kSkill || type == kProfession) {
        if (!folder_code.empty())
            in_folder_.emplace_back(node, codes_.try_emplace(std::string(folder_code), static_cast<uint32_t>(codes_.size())).first->second);
    }
    for (const Pointer& p : pointers) edges_.push_back({node, pack, p});
    if (type != kSpecialization) return;
    Images m{UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
    for (const auto& [field, index] : files) {
        if (field == kIconField) m.icon = index;
        else if (field == kBackgroundField) m.background = index;
        else if (field == kProfessionBigField) m.profession_big = index;
        else if (field == kProfessionField) m.profession = index;
        else images_ok_ = false;
    }
    // One specialization without its two pictures there, or with another: the fields moved.
    images_ok_ &= m.icon != UINT32_MAX && m.background != UINT32_MAX;
    images_.push_back(m);
}

void ProfessionScan::name_folder(std::string_view code, std::string_view name) {
    if (const uint16_t mask = folder_professions(name)) folders_[std::string(code)] = mask;
}

ContentProfessions ProfessionScan::finish(const std::function<std::optional<uint32_t>(uint32_t)>& pack_of,
                                          const std::vector<uint32_t>& file_refs) {
    ContentProfessions out;
    std::vector<uint16_t> mask_of_code(codes_.size(), 0);
    for (const auto& [code, number] : codes_)
        if (const auto it = folders_.find(code); it != folders_.end()) mask_of_code[number] = it->second;

    std::unordered_map<uint64_t, uint32_t> at;
    at.reserve(nodes_.size());
    for (uint32_t i = 0; i < nodes_.size(); ++i) at.emplace(nodes_[i].at, i);
    for (const auto& [node, code] : in_folder_)
        if (nodes_[node].type == kProfession) nodes_[node].mask = mask_of_code[code];

    // From type to type, so a source has its whole mask before it is followed.
    const auto follow = [&](uint32_t from, std::initializer_list<uint32_t> to) {
        for (const Edge& e : edges_) {
            const Node& n = nodes_[e.from];
            if (n.type != from || !n.mask) continue;
            const std::optional<uint32_t> pack = e.to.external ? pack_of(e.to.target_file_index) : e.pack;
            if (!pack) continue;
            const auto t = at.find(static_cast<uint64_t>(*pack) << 32 | e.to.offset);
            if (t == at.end() || std::find(to.begin(), to.end(), nodes_[t->second].type) == to.end()) continue;
            nodes_[t->second].mask |= n.mask;
        }
    };
    follow(kProfession, {kSpecialization, kTrack, kTrait, kSkill});
    follow(kSpecialization, {kTrait});
    follow(kTrait, {kSkill});
    follow(kTrack, {kSkill});
    for (const auto& [node, code] : in_folder_)
        if (nodes_[node].type == kSkill && !nodes_[node].mask) nodes_[node].mask = mask_of_code[code];

    for (const Node& n : nodes_)
        if (n.mask && n.type != kProfession) out.rows_.push_back({static_cast<uint64_t>(n.type) << 32 | n.id, n.mask});
    std::sort(out.rows_.begin(), out.rows_.end(), [](const auto& a, const auto& b) { return a.key < b.key; });
    out.rows_.erase(std::unique(out.rows_.begin(), out.rows_.end(), [](const auto& a, const auto& b) { return a.key == b.key; }),
                    out.rows_.end());

    if (images_ok_) {
        std::map<uint32_t, ImageRole> roles;
        const auto note = [&](uint32_t index, ImageRole role) {
            if (index >= file_refs.size() || !file_refs[index]) return;
            const auto [it, fresh] = roles.emplace(file_refs[index], role);
            if (!fresh && it->second != role) it->second = ImageRole::None;   // used as both
        };
        for (const Images& m : images_) {
            for (uint32_t i : {m.icon, m.profession_big, m.profession}) note(i, ImageRole::Icon);
            note(m.background, ImageRole::Background);
        }
        for (const auto& [file, role] : roles)
            if (role != ImageRole::None) out.roles_.emplace_back(file, role);
    }
    return out;
}

} // namespace castlemist::cmap
