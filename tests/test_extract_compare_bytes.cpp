// The byte compare (castlemist/extract/byte_compare.h), on made-up bytes.

#include "test_framework.h"

#include "castlemist/extract/byte_compare.h"

#include <algorithm>
#include <random>
#include <vector>

using namespace castlemist::extract;

namespace {

using Bytes = std::vector<uint8_t>;

Bytes noise(size_t size, uint32_t seed = 1) {
    std::mt19937 rng(seed);
    Bytes out(size);
    for (uint8_t& b : out) b = static_cast<uint8_t>(rng());
    return out;
}

void put(Bytes& b, size_t at, const Bytes& what) { b.insert(b.begin() + static_cast<ptrdiff_t>(at), what.begin(), what.end()); }

/// The pieces hold all of both files, in order, and every byte outside a change is equal.
void check_whole(const Bytes& a, const Bytes& b, const ByteCompare& r) {
    size_t i = 0, j = 0, differ = 0, left = 0, right = 0;
    for (const BytePiece& p : r.pieces) {
        CHECK_EQ(p.left, i);
        CHECK_EQ(p.right, j);
        i += p.left_size, j += p.right_size;
        if (p.kind == BytePiece::Kind::Beside) {
            CHECK_EQ(p.left_size, p.right_size);
            for (size_t k = 0; k < p.left_size; ++k) differ += a[p.left + k] != b[p.right + k];
        } else {
            CHECK(p.kind == BytePiece::Kind::OnlyLeft ? p.right_size == 0 && p.left_size > 0 : p.left_size == 0 && p.right_size > 0);
            left += p.left_size, right += p.right_size;
        }
    }
    CHECK_EQ(i, a.size());
    CHECK_EQ(j, b.size());
    CHECK_EQ(differ, r.differ);
    CHECK_EQ(left, r.only_left);
    CHECK_EQ(right, r.only_right);
    size_t marked = 0;
    for (const ByteChange& c : r.changes) {
        const BytePiece& p = r.pieces[c.piece];
        CHECK(c.size > 0 && c.at + c.size <= p.size());
        if (p.kind == BytePiece::Kind::Beside)
            for (size_t k = c.at; k < c.at + c.size; ++k) marked += a[p.left + k] != b[p.right + k];
    }
    if (!r.cut) CHECK_EQ(marked, differ);
}

} // namespace

CM_TEST(compare_bytes, the_same_bytes) {
    const Bytes a = noise(5000);
    const ByteCompare r = compare_bytes(a, a);
    CHECK(r.same);
    CHECK_EQ(r.pieces.size(), size_t{1});
    CHECK(r.changes.empty());
    CHECK(compare_bytes({}, {}).same);
}

CM_TEST(compare_bytes, changed_bytes_are_one_place_when_close) {
    const Bytes a = noise(5000);
    Bytes b = a;
    b[100] ^= 1, b[104] ^= 1, b[3000] ^= 1;
    const ByteCompare r = compare_bytes(a, b);
    check_whole(a, b, r);
    CHECK_FALSE(r.same);
    CHECK_EQ(r.differ, size_t{3});
    CHECK_EQ(r.changes.size(), size_t{2});
    CHECK_EQ(r.changes[0].at, size_t{100});
    CHECK_EQ(r.changes[0].size, size_t{5});
    CHECK_EQ(r.changes[1].at, size_t{3000});
}

CM_TEST(compare_bytes, bytes_put_in_do_not_change_what_follows) {
    const Bytes a = noise(40000);
    Bytes b = a;
    b[30000] ^= 0x55;
    put(b, 10000, noise(37, 7));
    ByteCompare r = compare_bytes(a, b);
    check_whole(a, b, r);
    CHECK_EQ(r.only_right, size_t{37});
    CHECK_EQ(r.only_left, size_t{0});
    CHECK_EQ(r.differ, size_t{1});
    CHECK_EQ(r.changes.size(), size_t{2});

    r = compare_bytes(b, a);
    check_whole(b, a, r);
    CHECK_EQ(r.only_left, size_t{37});
    CHECK_EQ(r.differ, size_t{1});
}

CM_TEST(compare_bytes, put_in_here_and_taken_out_there) {
    // Both files are as long: byte by byte nearly all between the two places would differ.
    const Bytes a = noise(20000);
    Bytes b = a;
    put(b, 5000, noise(24, 9));
    b.erase(b.begin() + 15000, b.begin() + 15024);
    const ByteCompare r = compare_bytes(a, b);
    check_whole(a, b, r);
    CHECK_EQ(r.only_left, size_t{24});
    CHECK_EQ(r.only_right, size_t{24});
    CHECK_EQ(r.differ, size_t{0});
}

CM_TEST(compare_bytes, any_edit_keeps_both_files_whole) {
    std::mt19937 rng(3);
    for (int round = 0; round < 200; ++round) {
        // Few values, so that blocks come more than once.
        Bytes a = noise(rng() % 3000, static_cast<uint32_t>(round));
        if (round % 2)
            for (uint8_t& v : a) v &= 1;
        Bytes b = a;
        for (int k = 0; k < 5 && !b.empty(); ++k) {
            const size_t at = rng() % b.size(), n = std::min<size_t>(rng() % 60, b.size() - at);
            if (rng() % 2) put(b, at, noise(n, static_cast<uint32_t>(k)));
            else b.erase(b.begin() + static_cast<ptrdiff_t>(at), b.begin() + static_cast<ptrdiff_t>(at + n));
        }
        check_whole(a, b, compare_bytes(a, b));
    }
    const Bytes empty, some = noise(50);
    check_whole(empty, some, compare_bytes(empty, some));
    check_whole(some, noise(900, 5), compare_bytes(some, noise(900, 5)));
}

CM_TEST(compare_bytes, limits_and_stop) {
    const Bytes a = noise(4000);
    Bytes b = a;
    put(b, 0, {1});
    ByteLimits few;
    few.match = 100;
    ByteCompare r = compare_bytes(a, b, nullptr, few);
    check_whole(a, b, r);
    CHECK(r.gave_up);
    CHECK_EQ(r.only_right, size_t{1});

    b = a;
    for (size_t i = 0; i < b.size(); i += 20) b[i] ^= 1;
    few = {};
    few.changes = 10;
    r = compare_bytes(a, b, nullptr, few);
    CHECK(r.cut);
    CHECK_EQ(r.changes.size(), size_t{10});
    CHECK_EQ(r.differ, size_t{200});

    const std::atomic<bool> stop{true};
    CHECK(compare_bytes(a, b, &stop).stopped);
}

CM_TEST(compare_bytes, rows_keep_the_two_beside_each_other) {
    const auto a = std::make_shared<const Bytes>(noise(100));
    Bytes changed = *a;
    changed[70] ^= 1;
    put(changed, 40, noise(20, 4));
    const auto b = std::make_shared<const Bytes>(std::move(changed));
    const ByteRows rows(a, b, std::make_shared<const ByteCompare>(compare_bytes(*a, *b)));
    // 40 bytes beside each other, 20 only right, 60 beside: 3 + 2 + 4 rows.
    CHECK_EQ(rows.size(), size_t{9});
    CHECK_EQ(rows.row(2).left_size, size_t{8});
    CHECK_EQ(rows.row(2).changed, 0u);
    CHECK_EQ(rows.row(3).left_size, size_t{0});
    CHECK_EQ(rows.row(3).right, size_t{40});
    CHECK_EQ(rows.row(3).changed, 0xFFFFu);
    CHECK_EQ(rows.row(4).right_size, size_t{4});
    CHECK_EQ(rows.row(5).left, size_t{40});
    CHECK_EQ(rows.row(5).right, size_t{60});
    CHECK_EQ(rows.row(6).changed, 1u << 14);   // 70 = 40 + 16 + 14
    CHECK_EQ(rows.next_change(-1), 0);
    CHECK_EQ(rows.row_of(0), size_t{3});
    CHECK_EQ(rows.next_change(3), 1);
    CHECK_EQ(rows.row_of(1), size_t{6});
    CHECK_EQ(rows.next_change(6), -1);
    CHECK_EQ(rows.previous_change(6), 0);
    CHECK_EQ(rows.previous_change(3), -1);
    CHECK_EQ(rows.previous_change(9), 1);
}
