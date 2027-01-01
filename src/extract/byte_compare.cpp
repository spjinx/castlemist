/// @file
/// @brief The byte compare (castlemist/extract/byte_compare.h).

#include "castlemist/extract/byte_compare.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace castlemist::extract {
namespace {

using Bytes = std::span<const uint8_t>;

constexpr size_t kJoin = 8;   // fewer equal bytes than this between two differences: one change
constexpr size_t kBlocks[] = {64, 16};

/// A stretch both files have.
struct Match {
    size_t left, right, size;
};

size_t equal_from(Bytes a, size_t i, Bytes b, size_t j, size_t most) {
    size_t n = 0;
    while (n + 64 <= most && std::memcmp(a.data() + i + n, b.data() + j + n, 64) == 0) n += 64;
    while (n < most && a[i + n] == b[j + n]) ++n;
    return n;
}

size_t equal_before(Bytes a, size_t i, Bytes b, size_t j, size_t most) {
    size_t n = 0;
    while (n < most && a[i - 1 - n] == b[j - 1 - n]) ++n;
    return n;
}

/// A hash of the last @p size bytes that moves on a byte at a time.
class Rolling {
public:
    explicit Rolling(size_t size) {
        for (size_t i = 0; i < size; ++i) out_ *= kBase;
    }
    void start(const uint8_t* p, size_t size) {
        h_ = 0;
        for (size_t i = 0; i < size; ++i) h_ = (h_ + p[i] + 1) * kBase;
    }
    void move(uint8_t gone, uint8_t come) { h_ = (h_ + come + 1) * kBase - (gone + uint64_t{1}) * out_ * kBase; }
    uint64_t value() const { return h_ ^ (h_ >> 29); }

private:
    static constexpr uint64_t kBase = 0x9E3779B97F4A7C15ull | 1;
    uint64_t h_ = 0, out_ = 1;
};

/// The longest run of matches that goes forward in both files (they come sorted by left).
std::vector<Match> forward(const std::vector<Match>& all) {
    std::vector<size_t> tail, before(all.size(), SIZE_MAX);   // tail[k]: where a run of k + 1 ends with the smallest right
    for (size_t i = 0; i < all.size(); ++i) {
        const auto at = std::lower_bound(tail.begin(), tail.end(), all[i].right, [&](size_t t, size_t r) { return all[t].right < r; });
        if (at != tail.begin()) before[i] = *(at - 1);
        if (at == tail.end()) tail.push_back(i);
        else *at = i;
    }
    std::vector<Match> out;
    for (size_t i = tail.empty() ? SIZE_MAX : tail.back(); i != SIZE_MAX; i = before[i]) out.push_back(all[i]);
    std::reverse(out.begin(), out.end());
    return out;
}

struct Matcher {
    Bytes a, b;
    const std::atomic<bool>* stop;
    std::vector<Match> out;

    bool stopped() const { return stop && stop->load(std::memory_order_relaxed); }

    /// Matches a[i, ie) with b[j, je), with blocks of kBlocks[level] and smaller.
    void range(size_t i, size_t ie, size_t j, size_t je, size_t level) {
        if (stopped()) return;
        const size_t before = equal_from(a, i, b, j, std::min(ie - i, je - j));
        if (before) out.push_back({i, j, before});
        i += before, j += before;
        const size_t after = equal_before(a, ie, b, je, std::min(ie - i, je - j));
        ie -= after, je -= after;
        // As many bytes on both sides: byte by byte is what a person expects, unless most of them
        // differ then (some bytes were put in and as many taken out elsewhere).
        if (ie - i != je - j || mostly_other(i, j, ie - i)) blocks(i, ie, j, je, level);
        if (after) out.push_back({ie, je, after});
    }

    bool mostly_other(size_t i, size_t j, size_t size) const {
        size_t other = 0;
        for (size_t k = 0; k < size; ++k) other += a[i + k] != b[j + k];
        return size >= 64 && other > size / 2;
    }

    void blocks(size_t i, size_t ie, size_t j, size_t je, size_t level) {
        for (; level < std::size(kBlocks); ++level) {
            const size_t n = kBlocks[level];
            if (ie - i < n || je - j < n) continue;
            std::vector<Match> found = forward(anchors(i, ie, j, je, n));
            if (found.empty()) continue;
            // Each match grows both ways, and what lies between two of them is looked at again.
            size_t li = i, lj = j;
            for (const Match& m : found) {
                if (stopped()) return;
                if (m.left < li || m.right < lj) continue;   // inside the one before
                const size_t back = equal_before(a, m.left, b, m.right, std::min(m.left - li, m.right - lj));
                const size_t on = equal_from(a, m.left, b, m.right, std::min(ie - m.left, je - m.right));
                if (m.left - back > li || m.right - back > lj) range(li, m.left - back, lj, m.right - back, level + 1);
                out.push_back({m.left - back, m.right - back, back + on});
                li = m.left + on, lj = m.right + on;
            }
            if (li < ie || lj < je) range(li, ie, lj, je, level + 1);
            return;
        }
    }

    /// Blocks of @p n bytes that each side has exactly once.
    std::vector<Match> anchors(size_t i, size_t ie, size_t j, size_t je, size_t n) const {
        struct Seen {
            size_t left = 0, right = 0;
            uint32_t lefts = 0, rights = 0;
        };
        std::unordered_map<uint64_t, Seen> seen;
        seen.reserve((ie - i) / n * 2);
        Rolling h(n);
        for (size_t p = i; p + n <= ie; p += n) {
            h.start(a.data() + p, n);
            Seen& s = seen[h.value()];
            s.left = p, ++s.lefts;
        }
        h.start(b.data() + j, n);
        for (size_t p = j;; ++p) {
            if (const auto it = seen.find(h.value()); it != seen.end() && it->second.lefts == 1) it->second.right = p, ++it->second.rights;
            if (p + n >= je || ((p & 0xFFFFF) == 0 && stopped())) break;
            h.move(b[p], b[p + n]);
        }
        std::vector<Match> found;
        for (const auto& [key, s] : seen)
            if (s.lefts == 1 && s.rights == 1 && std::memcmp(a.data() + s.left, b.data() + s.right, n) == 0) found.push_back({s.left, s.right, n});
        std::ranges::sort(found, {}, &Match::left);
        return found;
    }
};

} // namespace

ByteCompare compare_bytes(Bytes a, Bytes b, const std::atomic<bool>* stop, const ByteLimits& limits) {
    ByteCompare r;
    Matcher m{a, b, stop, {}};
    if (a.size() + b.size() > limits.match && a.size() != b.size()) {
        r.gave_up = true;
        if (const size_t both = std::min(a.size(), b.size())) m.out.push_back({0, 0, both});
    } else {
        m.range(0, a.size(), 0, b.size(), 0);
    }
    if (m.stopped()) return r.stopped = true, r;

    // Matches on one diagonal, and changes of one size between them, are one piece.
    const auto add = [&r](BytePiece::Kind kind, size_t left, size_t right, size_t ls, size_t rs) {
        if (!ls && !rs) return;
        if (!r.pieces.empty()) {
            BytePiece& p = r.pieces.back();
            if (p.kind == kind) return p.left_size += ls, p.right_size += rs, void();
        }
        r.pieces.push_back({kind, left, right, ls, rs});
    };
    size_t i = 0, j = 0;
    const auto gap = [&](size_t ie, size_t je) {
        const size_t beside = std::min(ie - i, je - j);
        add(BytePiece::Kind::Beside, i, j, beside, beside);
        i += beside, j += beside;
        add(BytePiece::Kind::OnlyLeft, i, j, ie - i, 0);
        add(BytePiece::Kind::OnlyRight, ie, j, 0, je - j);
        i = ie, j = je;
    };
    for (const Match& x : m.out) {
        gap(x.left, x.right);
        add(BytePiece::Kind::Beside, i, j, x.size, x.size);
        i += x.size, j += x.size;
    }
    gap(a.size(), b.size());

    const auto change = [&](uint32_t piece, size_t at, size_t size) {
        if (r.changes.size() >= limits.changes) r.cut = true;
        else r.changes.push_back({piece, at, size});
    };
    for (uint32_t k = 0; k < r.pieces.size(); ++k) {
        const BytePiece& p = r.pieces[k];
        if (p.kind != BytePiece::Kind::Beside) {
            (p.kind == BytePiece::Kind::OnlyLeft ? r.only_left : r.only_right) += p.size();
            change(k, 0, p.size());
            continue;
        }
        size_t from = SIZE_MAX, last = 0;   // the change under way
        for (size_t at = 0; at < p.left_size;) {
            at += equal_from(a, p.left + at, b, p.right + at, p.left_size - at);
            if (at >= p.left_size) break;
            if ((r.differ & 0xFFFFF) == 0 && m.stopped()) {
                ByteCompare none;
                none.stopped = true;
                return none;
            }
            if (from != SIZE_MAX && at - last > kJoin) {
                change(k, from, last + 1 - from);
                from = SIZE_MAX;
            }
            if (from == SIZE_MAX) from = at;
            last = at++;
            ++r.differ;
        }
        if (from != SIZE_MAX) change(k, from, last + 1 - from);
    }
    r.same = r.changes.empty() && a.size() == b.size();
    return r;
}

ByteRows::ByteRows(Bytes left, Bytes right, std::shared_ptr<const ByteCompare> compare)
    : left_(std::move(left)), right_(std::move(right)), c_(std::move(compare)) {
    first_.reserve(c_->pieces.size());
    for (const BytePiece& p : c_->pieces) {
        first_.push_back(count_);
        count_ += (p.size() + kBytes - 1) / kBytes;
    }
}

ByteRows::Row ByteRows::row(size_t at) const {
    Row r;
    if (at >= count_) return r;
    const size_t k = static_cast<size_t>(std::upper_bound(first_.begin(), first_.end(), at) - first_.begin()) - 1;
    const BytePiece& p = c_->pieces[k];
    const size_t from = (at - first_[k]) * kBytes, n = std::min(kBytes, p.size() - from);
    r.kind = p.kind;
    r.left = p.left + (p.left_size ? from : 0);
    r.right = p.right + (p.right_size ? from : 0);
    r.left_size = p.left_size ? n : 0;
    r.right_size = p.right_size ? n : 0;
    for (size_t i = 0; i < n; ++i)
        if (p.kind != BytePiece::Kind::Beside || (*left_)[r.left + i] != (*right_)[r.right + i]) r.changed |= 1u << i;
    return r;
}

size_t ByteRows::row_of(size_t i) const {
    const ByteChange& c = c_->changes[i];
    return first_[c.piece] + c.at / kBytes;
}

int ByteRows::next_change(int at) const {
    size_t lo = 0, hi = c_->changes.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (static_cast<int64_t>(row_of(mid)) > at) hi = mid;
        else lo = mid + 1;
    }
    return lo < c_->changes.size() ? static_cast<int>(lo) : -1;
}

int ByteRows::previous_change(int at) const {
    size_t lo = 0, hi = c_->changes.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (static_cast<int64_t>(row_of(mid)) >= at) hi = mid;
        else lo = mid + 1;
    }
    return static_cast<int>(lo) - 1;
}

} // namespace castlemist::extract
