/// @file
/// @brief The one pass over the open index's entries (detail/index_columns.h).

#include "detail/index_columns.h"

#include "castlemist/db/index_db.h"

#include <cstring>
#include <unordered_map>

namespace castlemist::ui {
namespace {

// Distinct names and their places. The entries come in runs of the same type and
// container, so the last answer is tried first.
class Interner {
public:
    explicit Interner(std::vector<std::string>& names) : names_(names) {}
    uint32_t operator()(const char* s) {
        if (!s || !s[0]) return IndexMeta::kNoName;
        if (last_ < names_.size() && names_[last_] == s) return last_;
        const auto [it, added] = ids_.try_emplace(s, static_cast<uint32_t>(names_.size()));
        if (added) names_.emplace_back(s);
        return last_ = it->second;
    }

private:
    std::vector<std::string>& names_;
    std::unordered_map<std::string, uint32_t> ids_;
    uint32_t last_ = IndexMeta::kNoName;
};

} // namespace

void IndexMeta::set(uint32_t base_id, uint32_t type, uint32_t container) {
    if (base_id >= packed_.size()) packed_.resize(size_t{base_id} + 1, kAbsent);
    packed_[base_id] = (type & 0xFFFF) << 16 | (container & 0xFFFF);
}

bool IndexMeta::get(uint32_t base_id, Entry& out) const {
    if (base_id >= packed_.size() || packed_[base_id] == kAbsent) return false;
    out = {packed_[base_id] >> 16, packed_[base_id] & 0xFFFF};
    return true;
}

void IndexMeta::clear() { packed_ = {}; }

IndexColumns read_index_columns(const std::atomic<bool>* stop) {
    struct Stopped {};
    IndexColumns c;
    const size_t rows = castlemist::db::status().rows;
    c.meta.reserve(rows + 2);
    c.sizes.assign(rows + 2, 0);
    Interner type(c.type_names), container(c.container_names);
    // A damaged index can name any base id; no archive has this many entries.
    constexpr uint32_t kMaxBase = 1u << 26;
    const auto set_meta = [&](uint32_t base, const char* t, const char* k) {
        if (base <= kMaxBase) c.meta.set(base, type(t), container(k));
    };
    const auto set_size = [&](uint32_t base, long long size) {
        if (size <= 0 || base > kMaxBase) return;
        // Grow if this index's base ids aren't dense (Local.dat etc.); amortized.
        if (base >= c.sizes.size()) c.sizes.resize(size_t{base} + 4096, 0);
        c.sizes[base] = static_cast<uint64_t>(size);
    };
    try {
        castlemist::db::load_list_columns([&](uint32_t base, const char* t, const char* k, long long size) {
            if (stop && *stop) throw Stopped();
            set_meta(base, t, k);
            set_size(base, size);
        });
    } catch (const Stopped&) {   // whoever asked no longer wants it
    }
    return c;
}

} // namespace castlemist::ui
