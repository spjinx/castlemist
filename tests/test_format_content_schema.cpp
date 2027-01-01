/// @file
/// @brief Tests for the cntc/PackContent typed field decoder (content_schema.h).
///
/// There's no real Gw2.dat to pull a "Main" chunk from here, so these hand-
/// assemble the smallest possible packfile that satisfies the layout content_
/// schema.h's header comment describes: a PF/"cntc" wrapper, a "Main" chunk,
/// the flags + 11 array descriptors, and just enough payload in each array a
/// given test actually reads. PackBuilder below places those arrays at named
/// offsets so each test can point at the field it cares about by name instead
/// of a raw byte position.

#include "content_pack_fixture.h"
#include "test_framework.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_names.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

using namespace castlemist::cschema;

namespace {

// PF header (2) .. "cntc" tag (@8) .. "Main" chunk (@12, 8-byte chunk header +
// 8-byte inner sub-header, unused here) .. flags (@28) .. 11 array
// descriptors of {u32 count, i64 self-relative pointer} (@32, 12 bytes each).
constexpr size_t kChunkPos = 12;
constexpr size_t kBase = kChunkPos + 16;      // 28
constexpr size_t kArrDescBase = kBase + 4;    // 32
constexpr size_t kArrDescEnd = kArrDescBase + 11 * 12;  // 164: first free byte after the descriptor block

size_t arr_desc(int i) { return kArrDescBase + static_cast<size_t>(i) * 12; }

/// @brief Builds one synthetic PF "cntc" -> "Main" (PackContent) buffer.
struct PackBuilder {
    std::vector<uint8_t> d;

    void ensure(size_t sz) {
        if (d.size() >= sz) return;
        d.resize(sz, 0);
        const auto chunk_size = static_cast<uint32_t>(sz - (kChunkPos + 8));
        for (int i = 0; i < 4; ++i) d[kChunkPos + 4 + i] = static_cast<uint8_t>(chunk_size >> (8 * i));
    }
    void put_u32(size_t pos, uint32_t v) {
        ensure(pos + 4);
        for (int i = 0; i < 4; ++i) d[pos + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    void put_i64(size_t pos, int64_t v) {
        ensure(pos + 8);
        uint64_t u = static_cast<uint64_t>(v);
        for (int i = 0; i < 8; ++i) d[pos + i] = static_cast<uint8_t>(u >> (8 * i));
    }
    void put_bytes(size_t pos, std::initializer_list<uint8_t> bytes) {
        ensure(pos + bytes.size());
        size_t i = 0;
        for (uint8_t b : bytes) d[pos + (i++)] = b;
    }

    /// @brief Sets array descriptor `i`'s count and self-relative pointer to
    /// `target` (an absolute position in `d`). count == 0 leaves the pointer
    /// at 0 (an empty array), matching how the real format marks "unused".
    void set_dynarray(int i, uint32_t count, size_t target) {
        size_t p = arr_desc(i);
        put_u32(p, count);
        if (count != 0) put_i64(p + 4, static_cast<int64_t>(target) - static_cast<int64_t>(p + 4));
    }

    PackBuilder() : d(kArrDescEnd, 0) {
        put_bytes(0, {'P', 'F', 5, 0, 0, 0, kChunkPos, 0, 'c', 'n', 't', 'c'});
        put_bytes(kChunkPos, {'M', 'a', 'i', 'n'});
        put_u32(kChunkPos + 4, kArrDescEnd - (kChunkPos + 8));
    }
};

void check_namespace_table_rejected(const PackBuilder& b) {
    const auto metadata = parse_content_metadata(b.d);
    CHECK(metadata.has_value());
    CHECK_FALSE(metadata->namespaces.has_value());
}

} // namespace

CM_TEST(content_names, mangle_reproduces_the_three_gw2_anchors) {
    CHECK(mangle_name(u"Gw2") == u"PhM58");
    CHECK(mangle_name(u"Gw2.World") == u"o5W9b");
    CHECK(mangle_name(u"Gw2.Common") == u"1q3GI");
    CHECK(mangle_name(u"Gw2.world") == u"eK7oP");
    CHECK(mangle_name(u"Gw2.world") != u"o5W9b");
    CHECK(mangle_name(u"Gw2.\u6771\U0001f409") == u"asd4K");
    CHECK(mangle_name(std::u16string(28, u'a')) == u"ky3xF");
    CHECK(mangle_name(std::u16string(32, u'a')) == u"q8MfQ");
}

CM_TEST(content_names, mangles_multiple_utf16_chunks) {
    CHECK(mangle_name(std::u16string(33, u'a')) == u"VLh0s");
    CHECK(mangle_name(u"Gw2.World.Tyria.Wild.Delta.Audio.Areas.Events.Music") == u"RzQBz");
}

CM_TEST(content_names, walks_a_synthetic_tree_in_parent_order) {
    const std::vector<ContentNamespace> rows{
        {mangle_name(u"Root.Child.Leaf"), 2, 3},
        {mangle_name(u"Root"), 1, std::nullopt},
        {mangle_name(u"Root.Other"), 2, 1},
        {mangle_name(u"Root.Child"), 2, 1},
    };
    const std::vector<std::u16string> words{u"Other", u"Leaf", u"Child", u"Child"};
    const auto result = verify_namespace_names(rows, u"Root", words);
    CHECK(result.names == (std::vector<std::u16string>{
        u"Root.Child.Leaf", u"Root", u"Root.Other", u"Root.Child"}));
    CHECK_EQ(result.attempts, 6u);
    CHECK(result.has_verified_child == (std::vector<bool>{false, true, false, true}));
    CHECK_EQ(result.expected_incidental_matches, 9 * 0x1p-30);
    CHECK_FALSE(result.candidate_limit_reached);
    CHECK_FALSE(result.attempt_budget_limited);
    CHECK_FALSE(result.name_length_limited);
}

CM_TEST(content_names, accepts_interior_spaces_but_rejects_padding_controls_and_dots) {
    const std::vector<ContentNamespace> rows{
        {u"PhM58", 1, std::nullopt},
        {mangle_name(u"Gw2.Strike Mission"), 2, 0},
        {mangle_name(u"Gw2.Strike.Mission"), 2, 0},
    };
    const std::vector<std::u16string> words{
        u"Strike Mission", u" Strike", u"Mission ", u"Strike\tMission", u"Strike.Mission"};
    const auto result = verify_namespace_names(rows, u"Gw2", words);
    CHECK(result.names[1] == u"Gw2.Strike Mission");
    CHECK(result.names[2].empty());
    CHECK_EQ(result.attempts, 1u);
}

CM_TEST(content_names, rejects_unanchored_parent_duplicates_and_cycles) {
    const std::vector<ContentNamespace> rows{
        {u"PhM58", 1, std::nullopt},
        {u"o5W9b", 2, 2},  // Real World hash, wrong parent.
        {mangle_name(u"Gw2.Missing"), 2, 0},
        {u"1q3GI", 2, 0},
        {u"1q3GI", 2, 0},  // Two rows under the same parent have the same code.
        {mangle_name(u"Gw2.Common.Leaf"), 2, 3},
        {u"o5W9b", 2, 6},
        {u"o5W9b", 2, 999},
    };
    const std::vector<std::u16string> words{u"World", u"Common", u"Leaf", u"Missing.Child"};
    const auto result = verify_namespace_names(rows, u"Gw2", words, 3'000'000, {});  // the words alone
    CHECK(result.names[0] == u"Gw2");
    for (size_t i = 1; i < rows.size(); ++i) CHECK(result.names[i].empty());
    CHECK_EQ(result.ambiguous_rows, 2u);
    CHECK_EQ(result.expected_incidental_matches, 6 * 0x1p-30);
    CHECK_FALSE(result.has_verified_child[0]);
    CHECK(verify_namespace_names(rows, u"GW2", words).names[0].empty());
}

CM_TEST(content_names, leaves_a_match_blank_for_colliding_words_or_incomplete_search) {
    const std::vector<ContentNamespace> rows{{u"PhM58", 1, std::nullopt}, {u"o4+6I", 2, 0}};
    const std::vector<std::u16string> words{u"Word7895", u"Word13644"};
    CHECK(mangle_name(u"Gw2.Word7895") == u"o4+6I");
    CHECK(mangle_name(u"Gw2.Word13644") == u"o4+6I");

    const auto result = verify_namespace_names(rows, u"Gw2", words);
    CHECK(result.names[1].empty());
    CHECK_EQ(result.ambiguous_rows, 1u);
    CHECK_EQ(result.attempts, 2u);

    const auto limited = verify_namespace_names(rows, u"Gw2", words, 1, {});
    CHECK(limited.names[0] == u"Gw2");
    CHECK(limited.names[1].empty());
    CHECK(limited.attempt_budget_limited);
    CHECK_FALSE(limited.candidate_limit_reached);
    CHECK_FALSE(limited.name_length_limited);
    CHECK_EQ(limited.attempts, 0u);
    CHECK_EQ(limited.expected_incidental_matches, 0.0);
}

CM_TEST(content_names, requires_a_unique_parentless_root) {
    const std::vector<ContentNamespace> rows{
        {u"PhM58", 1, std::nullopt}, {u"PhM58", 1, std::nullopt}, {u"o5W9b", 2, 0},
    };
    const auto result = verify_namespace_names(rows, u"Gw2", std::vector<std::u16string>{u"World"});
    CHECK(result.names == std::vector<std::u16string>(rows.size()));
    CHECK_EQ(result.attempts, 0u);
}

CM_TEST(content_names, caps_candidates_before_deduplication) {
    const std::vector<ContentNamespace> rows{{u"PhM58", 1, std::nullopt}, {u"o5W9b", 2, 0}};
    std::vector<std::u16string> words(kNamespaceCandidateLimit, u"Common");
    words.push_back(u"World");
    const auto result = verify_namespace_names(rows, u"Gw2", words, 3'000'000, {});  // the words alone
    CHECK(result.candidate_limit_reached);
    CHECK_FALSE(result.attempt_budget_limited);
    CHECK_FALSE(result.name_length_limited);
    CHECK(result.names[1].empty());
    CHECK_EQ(result.attempts, 1u);
}

CM_TEST(content_names, accepts_the_300_unit_boundary_and_skips_longer_names) {
    const std::u16string segment(64, u'a');
    const std::u16string boundary(40, u'b');
    const std::vector<std::u16string> words{segment, boundary};
    std::u16string name = segment;
    std::vector<ContentNamespace> rows{{mangle_name(name), 1, std::nullopt}};
    for (uint32_t i = 0; i < 3; ++i) {
        name += u'.' + segment;
        rows.push_back({mangle_name(name), 2, i});
    }
    name += u'.' + boundary;
    CHECK_EQ(name.size(), 300u);
    rows.push_back({mangle_name(name), 2, 3});
    rows.push_back({mangle_name(name + u'.' + segment), 2, 4});

    const auto result = verify_namespace_names(rows, segment, words, 7);
    CHECK(result.names[4] == name);
    CHECK(result.names[5].empty());
    CHECK(result.name_length_limited);
    CHECK_FALSE(result.attempt_budget_limited);
    CHECK_FALSE(result.candidate_limit_reached);
    CHECK_EQ(result.attempts, 7u);
    CHECK_EQ(result.expected_incidental_matches, 7 * 0x1p-30);
}

CM_TEST(content_schema, reads_a_bounded_string_table_without_content_objects) {
    PackBuilder b;
    const size_t strings = kArrDescEnd;
    const size_t label = strings + 16;
    b.set_dynarray(9, 2, strings);
    b.put_i64(strings, 16);
    b.put_i64(strings + 8, 0);
    b.put_bytes(label, {'A', 0, 'B', 0, 'C', 0, 0, 0});
    const auto limited = parse_content_strings(b.d, 1, 2);
    CHECK(limited.has_value());
    CHECK(*limited == (std::vector<std::wstring>{L"AB"}));
    const auto both = parse_content_strings(b.d, 2, 8);
    CHECK(both.has_value());
    CHECK(*both == (std::vector<std::wstring>{L"ABC", L""}));

    b.put_i64(arr_desc(9) + 4, 0);
    CHECK_FALSE(parse_content_strings(b.d, 1, 2).has_value());
}

CM_TEST(content_schema, decode_fileref_pair_reconstructs_a_biased_two_u16_id) {
    // low=0x02F3 (755), high=0x0100 (256): filename = 0xff00*0 + (755-256) + 1 = 500.
    std::vector<uint8_t> pair{0xF3, 0x02, 0x00, 0x01};
    CHECK_EQ(decode_fileref_pair(pair, 0), 500u);
}

CM_TEST(content_schema, decode_fileref_pair_treats_a_sub_256_half_as_a_terminator) {
    std::vector<uint8_t> unset{0x00, 0x00, 0x00, 0x00};
    CHECK_EQ(decode_fileref_pair(unset, 0), 0u);
}

CM_TEST(content_schema, reads_packed_type_rows_and_namespace_codes) {
    PackBuilder b;
    const size_t types = kArrDescEnd;
    const size_t root_code = types + 34;
    const size_t namespaces = root_code + 12;
    const size_t child_code = namespaces + 32;
    b.set_dynarray(0, 2, types);
    b.put_u32(types, 0);
    b.put_u32(types + 4, 20);
    b.put_u32(types + 8, 40);
    b.put_u32(types + 12, 24);
    b.put_bytes(types + 16, {1});
    for (size_t field = 0; field < 16; field += 4) b.put_u32(types + 17 + field, UINT32_MAX);
    b.put_bytes(types + 33, {0});

    b.set_dynarray(1, 2, namespaces);
    b.put_bytes(root_code, {'P', 0, 'h', 0, 'M', 0, '5', 0, '8', 0, 0, 0});
    b.put_i64(namespaces, -12);  // Backward pointer to the root's name code.
    b.put_u32(namespaces + 8, 1);
    b.put_u32(namespaces + 12, UINT32_MAX);
    b.put_i64(namespaces + 16, 16);
    b.put_u32(namespaces + 24, 2);
    b.put_u32(namespaces + 28, 0);
    b.put_bytes(child_code, {'1', 0, 'q', 0, '3', 0, 'G', 0, 'I', 0, 0, 0});

    const auto metadata = parse_content_metadata(b.d);
    CHECK(metadata.has_value());
    CHECK(metadata->type_infos.has_value());
    CHECK(metadata->namespaces.has_value());
    const auto& type_infos = *metadata->type_infos;
    const auto& rows = *metadata->namespaces;
    CHECK_EQ(type_infos.size(), 2u);
    CHECK(type_infos[0].guid_offset == 0u);
    CHECK(type_infos[0].uid_offset == 20u);
    CHECK(type_infos[0].data_id_offset == 40u);
    CHECK(type_infos[0].name_offset == 24u);
    CHECK(type_infos[0].track_references);
    CHECK_FALSE(type_infos[1].guid_offset.has_value());
    CHECK_FALSE(type_infos[1].uid_offset.has_value());
    CHECK_FALSE(type_infos[1].data_id_offset.has_value());
    CHECK_FALSE(type_infos[1].name_offset.has_value());
    CHECK_FALSE(type_infos[1].track_references);
    CHECK_EQ(rows.size(), 2u);
    CHECK(rows[0].name_code == u"PhM58");
    CHECK_EQ(rows[0].domain, 1u);
    CHECK_FALSE(rows[0].parent_index.has_value());
    CHECK(rows[1].name_code == u"1q3GI");
    CHECK_EQ(rows[1].domain, 2u);
    CHECK(rows[1].parent_index == 0u);
}

CM_TEST(content_schema, rejects_truncated_or_invalid_metadata_arrays) {
    PackBuilder b;
    const auto empty = parse_content_metadata(b.d);
    CHECK(empty.has_value());
    CHECK(empty->type_infos && empty->type_infos->empty());
    CHECK(empty->namespaces && empty->namespaces->empty());

    b.d.pop_back();
    CHECK_FALSE(parse_content_metadata(b.d).has_value());

    for (int index : {0, 1}) {
        b = PackBuilder{};
        const auto check_invalid_table = [&] {
            const auto metadata = parse_content_metadata(b.d);
            CHECK(metadata.has_value());
            CHECK_EQ(metadata->type_infos.has_value(), index != 0);
            CHECK_EQ(metadata->namespaces.has_value(), index != 1);
            CHECK_EQ(parse_content_type_infos(b.d).has_value(), index != 0);
        };
        const size_t stride = index == 0 ? 17 : 16;
        b.ensure(kArrDescEnd + stride - 1);
        b.set_dynarray(index, 1, kArrDescEnd);
        check_invalid_table();

        // A byte outside Main cannot satisfy an array's bounds.
        b.d.push_back(0);
        check_invalid_table();

        b.ensure(kArrDescEnd + stride + 1);
        b.set_dynarray(index, UINT32_MAX, kArrDescEnd);
        check_invalid_table();

        b.set_dynarray(index, 1, kArrDescEnd);
        for (const int64_t rel : {int64_t{0}, std::numeric_limits<int64_t>::min(),
                                  std::numeric_limits<int64_t>::max()}) {
            b.put_i64(arr_desc(index) + 4, rel);
            check_invalid_table();
        }
    }
}

CM_TEST(content_schema, rejects_invalid_namespace_parents_and_name_targets) {
    PackBuilder b;
    const size_t ns = kArrDescEnd;
    const size_t name = ns + 16;
    b.set_dynarray(1, 1, ns);
    b.put_i64(ns, 16);
    b.put_u32(ns + 12, 1);  // First index outside the table.
    b.put_bytes(name, {'X', 0, 0, 0});
    check_namespace_table_rejected(b);

    b.put_u32(ns + 12, UINT32_MAX);
    const auto valid = parse_content_metadata(b.d);
    CHECK(valid && valid->namespaces);
    b.put_i64(ns, std::numeric_limits<int64_t>::min());
    check_namespace_table_rejected(b);
    b.put_i64(ns, std::numeric_limits<int64_t>::max());
    check_namespace_table_rejected(b);

    b.put_i64(ns, 16);
    b.put_bytes(name + 2, {'Y', 0});  // No terminator before the end of Main.
    check_namespace_table_rejected(b);
}

CM_TEST(content_schema, rejects_a_missing_or_malformed_main_chunk) {
    CHECK(parse_content_metadata(PackBuilder{}.d).has_value());

    PackBuilder b;
    b.d[2] = 1;  // PF32: the array pointers are not 64-bit.
    CHECK_FALSE(parse_content_metadata(b.d).has_value());

    b = PackBuilder{};
    b.d[kChunkPos] = 'X';  // The only chunk is not Main.
    CHECK_FALSE(parse_content_metadata(b.d).has_value());

    b = PackBuilder{};
    b.put_u32(kChunkPos + 4, 7);  // Smaller than the chunk's own sub-header.
    CHECK_FALSE(parse_content_metadata(b.d).has_value());

    b = PackBuilder{};
    b.put_u32(kChunkPos + 4, static_cast<uint32_t>(b.d.size()));  // Runs past the end.
    CHECK_FALSE(parse_content_metadata(b.d).has_value());

    b = PackBuilder{};
    b.put_u32(kChunkPos + 4, 8 + 11 * 12);  // Too short for flags and 11 descriptors.
    CHECK_FALSE(parse_content_metadata(b.d).has_value());
}

CM_TEST(content_schema, bounds_namespace_names_and_their_targets) {
    PackBuilder b;
    const size_t ns = kArrDescEnd;
    const size_t name = ns + 16;
    b.set_dynarray(1, 1, ns);
    b.put_i64(ns, 16);
    b.put_u32(ns + 12, UINT32_MAX);
    for (size_t i = 0; i < 300; ++i) b.put_bytes(name + i * 2, {'a', 0});
    b.put_bytes(name + 600, {0, 0});
    const auto longest = parse_content_metadata(b.d);
    CHECK(longest && longest->namespaces);
    CHECK_EQ(longest->namespaces->front().name_code.size(), size_t{300});

    b.put_bytes(name + 600, {'a', 0, 0, 0});  // 301 units.
    check_namespace_table_rejected(b);

    // A name pointer back into the descriptor block.
    b.put_i64(ns, static_cast<int64_t>(arr_desc(0)) - static_cast<int64_t>(ns));
    check_namespace_table_rejected(b);

    // Parents are only range-checked; a self-reference is reported as stored.
    b.put_i64(ns, 0);
    b.put_u32(ns + 12, 0);
    const auto self = parse_content_metadata(b.d);
    CHECK(self && self->namespaces);
    CHECK(self->namespaces->front().name_code.empty());
    CHECK(self->namespaces->front().parent_index == 0u);
}

CM_TEST(content_schema, each_bad_metadata_table_leaves_the_other_table_and_objects_decodable) {
    PackBuilder b;
    const size_t entries = kArrDescEnd;
    b.put_u32(entries, CONTENT_TYPE_SKINS);
    b.ensure(entries + 16);
    b.set_dynarray(3, 1, entries);
    const size_t content = entries + 16;
    b.put_u32(content + 20, 7);
    b.put_u32(content + 40, 1234);
    b.ensure(content + 48);
    b.set_dynarray(10, 48, content);

    const size_t types = content + 48;
    const size_t namespaces = types + (CONTENT_TYPE_ITEMS + 1) * 17;
    b.ensure(namespaces + 16);
    b.set_dynarray(0, CONTENT_TYPE_ITEMS + 1, types);
    b.put_u32(types + CONTENT_TYPE_ITEMS * 17 + 8, 44);
    b.set_dynarray(1, 1, namespaces);
    b.put_i64(namespaces, 16);
    b.put_u32(namespaces + 12, 1);  // Invalid parent.
    b.put_bytes(namespaces + 16, {'P', 0, 'h', 0, 'M', 0, '5', 0, '8', 0, 0, 0});

    const auto check_skin = [](const ContentPack& pack) {
        const auto skins = get_objects_of_type(pack, CONTENT_TYPE_SKINS);
        CHECK_EQ(skins.size(), size_t{1});
        CHECK_EQ(skins[0].unique_id(), 7u);
        CHECK_EQ(skins[0].data_id(), 1234u);
    };
    auto pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    CHECK_FALSE(pack->metadata.namespaces.has_value());
    CHECK(pack->metadata.type_infos.has_value());
    CHECK(pack->metadata.type_infos->at(CONTENT_TYPE_ITEMS).data_id_offset == 44u);
    const auto type_infos = parse_content_type_infos(b.d);
    CHECK(type_infos.has_value());
    CHECK(type_infos->at(CONTENT_TYPE_ITEMS).data_id_offset == 44u);
    check_skin(*pack);

    b.put_u32(namespaces + 12, UINT32_MAX);
    b.put_i64(arr_desc(0) + 4, 0);  // A nonempty type table with a null pointer.
    pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    CHECK_FALSE(pack->metadata.type_infos.has_value());
    CHECK(pack->metadata.namespaces.has_value());
    CHECK(pack->metadata.namespaces->front().name_code == u"PhM58");
    check_skin(*pack);
}

CM_TEST(content_schema, bounds_decoded_metadata_even_when_names_share_a_target) {
    PackBuilder b;
    const size_t entries = kArrDescEnd;
    const size_t content = entries + 16;
    const size_t namespaces = content + 24;
    constexpr uint32_t rows = 16000;
    const size_t name = namespaces + rows * 16;
    b.set_dynarray(3, 1, entries);
    b.put_u32(entries, CONTENT_TYPE_SKINS);
    b.set_dynarray(10, 24, content);
    b.put_u32(content + CONTENT_UID_OFFSET, 7);
    b.set_dynarray(1, rows, namespaces);
    b.ensure(name + 602);
    for (size_t i = 0; i < 300; ++i) b.d[name + i * 2] = 'a';
    for (size_t row = namespaces; row < name; row += 16) {
        b.put_i64(row, static_cast<int64_t>(name - row));
        b.put_u32(row + 12, UINT32_MAX);
    }

    // The disk table fits and each name is valid, but the decoded names alone
    // would exceed the table budget.
    const auto pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    CHECK(pack->metadata.type_infos && pack->metadata.type_infos->empty());
    CHECK_FALSE(pack->metadata.namespaces.has_value());
    const auto objects = get_objects(*pack);
    CHECK_EQ(objects.size(), 1u);
    CHECK_EQ(objects.front().unique_id(), 7u);

    b.set_dynarray(1, 2, namespaces);
    const auto metadata = parse_content_metadata(b.d);
    CHECK(metadata && metadata->namespaces);
    CHECK_EQ(metadata->namespaces->at(0).name_code.size(), 300u);
    CHECK(metadata->namespaces->at(0).name_code == metadata->namespaces->at(1).name_code);

    // In-bounds type rows also have a decoded size limit.
    constexpr uint32_t type_count = 300000;
    const size_t types = name + 602;
    b.ensure(types + type_count * 17);
    b.set_dynarray(0, type_count, types);
    const auto oversized_types = parse_content_metadata(b.d);
    CHECK(oversized_types && oversized_types->namespaces);
    CHECK_FALSE(oversized_types->type_infos.has_value());
    CHECK_FALSE(parse_content_type_infos(b.d).has_value());
}

CM_TEST(content_schema, uses_only_in_range_offsets_and_requires_uid_in_each_slice) {
    ContentPack pack;
    pack.content.resize(56);
    pack.content[32 + CONTENT_UID_OFFSET] = 7;
    pack.index_entries = {{CONTENT_TYPE_ITEMS, 0}, {CONTENT_TYPE_SKINS, 32},
                          {CONTENT_TYPE_MAPS, 8}, {CONTENT_TYPE_ITEMS, 56},
                          {CONTENT_TYPE_ITEMS, 100}};

    const auto objects = get_objects(pack);
    CHECK_EQ(objects.size(), 2u);
    CHECK_EQ(objects[0].begin, 8u);
    CHECK_EQ(objects[0].end, 32u);
    CHECK_EQ(objects[1].begin, 32u);
    CHECK_EQ(objects[1].end, 56u);
    CHECK_EQ(objects[1].unique_id(), 7u);
}

CM_TEST(content_schema, warns_on_missing_types_and_different_field_offsets) {
    namespace cmap = castlemist::cmap;
    std::vector<ContentTypeInfo> types(303, {0, 20, 40, 24, false});
    types[cmap::CONTENT_TYPE_CONTAINER].data_id_offset.reset();
    types[cmap::CONTENT_TYPE_PALETTE].data_id_offset.reset();
    CHECK(content_type_warnings(types).empty());

    types[cmap::CONTENT_TYPE_ITEM].uid_offset = 28;
    types[cmap::CONTENT_TYPE_CONTAINER].data_id_offset = 40;
    types.pop_back();
    const auto warnings = content_type_warnings(types);
    CHECK_EQ(warnings.size(), 3u);
    CHECK_EQ(warnings[0], std::string("Item (type 35) uid: game declares +28, Castlemist expects +20"));
    CHECK_EQ(warnings[1], std::string("Container (type 240) dataId: game declares +40, Castlemist expects absent"));
    CHECK_EQ(warnings[2], std::string("Mount Skin (type 302) is missing from the type list"));
}

CM_TEST(content_schema, parses_item_fields_and_resolves_its_icon_through_file_refs) {
    PackBuilder b;

    // fileRefs (array 2): two Fileref pointers at kArrDescEnd, then their
    // {lowPart,highPart} pairs right after -- fileRefs[0] = 500, [1] = 777.
    size_t frPtrs = kArrDescEnd;             // 164
    size_t frPairs = frPtrs + 2 * 8;         // 180
    b.put_i64(frPtrs + 0, static_cast<int64_t>(frPairs) - static_cast<int64_t>(frPtrs));            // -> 180
    b.put_i64(frPtrs + 8, static_cast<int64_t>(frPairs + 4) - static_cast<int64_t>(frPtrs + 8));    // -> 184
    b.put_bytes(frPairs + 0, {0xF3, 0x02, 0x00, 0x01});  // fileId 500
    b.put_bytes(frPairs + 4, {0x08, 0x04, 0x00, 0x01});  // fileId 777
    b.set_dynarray(2, 2, frPtrs);

    // indexEntries (array 3): one object, type@+0, beginning at content-relative
    // offset 0 (the default @+4 -- PackBuilder zero-fills).
    size_t ieTable = frPairs + 8;  // 188
    b.put_u32(ieTable, CONTENT_TYPE_ITEMS);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);

    // content (array 10): one Items object, 288 bytes.
    size_t cOff = 300;
    uint32_t cLen = 288;
    b.put_u32(cOff + 44, static_cast<uint32_t>(ItemType::Armor));
    b.put_u32(cOff + 64, 0);   // icon field: fileRefs[0]
    b.put_u32(cOff + 96, static_cast<uint32_t>(ItemRarity::Exotic));
    b.put_u32(cOff + 116, 80);  // level
    b.put_u32(cOff + 184, static_cast<uint32_t>(ArmorSlot::Coat));
    b.put_u32(cOff + 280, static_cast<uint32_t>(ArmorWeightClass::Heavy));
    b.ensure(cOff + cLen);
    b.set_dynarray(10, cLen, cOff);

    auto pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    CHECK_EQ(pack->file_refs.size(), size_t{2});
    CHECK_EQ(pack->file_refs[0], 500u);
    CHECK_EQ(pack->file_refs[1], 777u);

    std::vector<ContentObject> items = get_objects_of_type(*pack, CONTENT_TYPE_ITEMS);
    CHECK_EQ(items.size(), size_t{1});
    const ContentObject& item = items[0];
    CHECK_EQ(item.type, CONTENT_TYPE_ITEMS);

    ItemFields fields = decode_item_fields(item);
    CHECK_EQ(fields.item_type_raw, static_cast<uint32_t>(ItemType::Armor));
    CHECK_EQ(fields.rarity_raw, static_cast<uint32_t>(ItemRarity::Exotic));
    CHECK_EQ(fields.level, 80u);
    CHECK(fields.armor_slot_raw.has_value());
    CHECK_EQ(*fields.armor_slot_raw, static_cast<uint32_t>(ArmorSlot::Coat));
    CHECK(fields.armor_weight_class_raw.has_value());
    CHECK_EQ(*fields.armor_weight_class_raw, static_cast<uint32_t>(ArmorWeightClass::Heavy));

    CHECK_EQ(std::string(to_string(ItemType::Armor)), std::string("Armor"));
    CHECK_EQ(std::string(to_string(ItemRarity::Exotic)), std::string("Exotic"));
    CHECK_EQ(std::string(asset_ref_label(CONTENT_TYPE_ITEMS, 64)), std::string("icon"));

    std::optional<uint32_t> icon = resolve_asset_ref(*pack, item, 64);
    CHECK(icon.has_value());
    CHECK_EQ(*icon, 500u);  // regression check for the idx==0-is-not-"unset" fix
}

CM_TEST(content_schema, the_icon_and_the_main_model_of_each_type_are_known) {
    const auto label = [](uint32_t type, uint32_t at) { return std::string(asset_ref_label(type, at)); };
    CHECK_EQ(label(CONTENT_TYPE_SKINS, 48), std::string("model"));
    CHECK_EQ(label(CONTENT_TYPE_SKINS, 88), std::string("icon"));
    CHECK_EQ(label(CONTENT_TYPE_SKINS, 224), std::string("model variant"));
    CHECK_EQ(label(CONTENT_TYPE_SKINS, 256), std::string("model variant"));
    CHECK_EQ(label(CONTENT_TYPE_SKINS, 192), std::string("file ref"));   // before the list
    CHECK_EQ(label(30, 64), std::string("model"));
    CHECK_EQ(label(30, 152), std::string("icon"));
    CHECK_EQ(label(67, 240), std::string("model"));
    CHECK_EQ(label(67, 0), std::string("file ref"));   // no icon known: not at the first byte
    CHECK_EQ(label(434, 48), std::string("file ref"));
}

CM_TEST(content_schema, non_armor_items_do_not_decode_armor_only_fields) {
    PackBuilder b;
    size_t cOff = 300;
    b.put_u32(cOff + 44, static_cast<uint32_t>(ItemType::Weapon));
    b.ensure(cOff + 288);
    size_t ieTable = kArrDescEnd;
    b.put_u32(ieTable, CONTENT_TYPE_ITEMS);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);
    b.set_dynarray(10, 288, cOff);

    auto pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    ItemFields fields = decode_item_fields(get_objects_of_type(*pack, CONTENT_TYPE_ITEMS)[0]);
    CHECK_EQ(fields.item_type_raw, static_cast<uint32_t>(ItemType::Weapon));
    CHECK_FALSE(fields.armor_slot_raw.has_value());
    CHECK_FALSE(fields.armor_weight_class_raw.has_value());
}

// ---- content_map (castlemist::cmap) ----------------------------------------
// Lives here to reuse PackBuilder. Mirrors the real layout measured against a
// live Gw2.dat (Astralaria: API skin 6506 is the cntc object with dataId@+40 ==
// 6506 and uid@+20 == 13497; its +48 model slot holds fileRefs index 27344,
// not a fileId, and only one pack in the whole datastore carries fileRefs).

namespace {

// One Skins object (dataId@+40, uid@+20) whose +48 slot is a fileIndices reloc
// holding `ref_index` -- an index into the shared fileRefs table.
std::vector<uint8_t> skin_pack(uint32_t uid, uint32_t data_id, uint32_t ref_index) {
    PackBuilder b;
    size_t ieTable = kArrDescEnd;
    b.put_u32(ieTable, CONTENT_TYPE_SKINS);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);
    size_t fiTable = ieTable + 16;
    b.put_u32(fiTable, 48);  // reloc: content-relative offset of the model slot
    b.set_dynarray(6, 1, fiTable);
    size_t cOff = 300;
    b.put_u32(cOff + 16, CONTENT_TYPE_SKINS);
    b.put_u32(cOff + 20, uid);
    b.put_u32(cOff + 40, data_id);
    b.put_u32(cOff + 48, ref_index);
    b.ensure(cOff + 128);
    b.set_dynarray(10, 128, cOff);
    return b.d;
}

// Place the object at a nonzero content offset. The local pointer is relative
// to the content array, not the object. Older fixtures have no such relocation.
std::vector<uint8_t> skin_pack_with_token(uint32_t data_id, uint32_t ref_index, uint64_t token,
                                          uint32_t block = 216, bool relocated = true,
                                          uint32_t variants = 0) {
    PackBuilder b;
    constexpr uint32_t start = 64;
    constexpr size_t ie = kArrDescEnd, fi = ie + 16, lo = fi + 4;
    b.put_u32(ie, CONTENT_TYPE_SKINS);
    b.put_u32(ie + 4, start);
    b.set_dynarray(3, 1, ie);
    b.put_u32(fi, start + 48);
    b.set_dynarray(6, 1, fi);
    constexpr size_t content = 300, skin = content + start;
    b.put_u32(skin + 16, CONTENT_TYPE_SKINS);
    b.put_u32(skin + 40, data_id);
    b.put_u32(skin + 48, ref_index);
    uint32_t count = 0;
    if (variants) {
        b.put_u32(lo + 4 * count++, start + 56);
        b.put_i64(skin + 56, start + block - 32 * variants);
        b.put_u32(skin + 64, variants);
    }
    if (relocated) {
        b.put_u32(lo + 4 * count++, start + 136);
        b.put_i64(skin + 136, start + block);
    }
    b.set_dynarray(4, count, lo);
    b.put_i64(skin + block, static_cast<int64_t>(token));
    b.ensure(skin + block + 104);
    b.set_dynarray(10, start + block + 104, content);
    return b.d;
}

// A pack carrying only the shared fileRefs table: [0] = 500, [1] = 777.
std::vector<uint8_t> file_refs_pack() {
    PackBuilder b;
    size_t frPtrs = kArrDescEnd;
    size_t frPairs = frPtrs + 2 * 8;
    b.put_i64(frPtrs + 0, static_cast<int64_t>(frPairs) - static_cast<int64_t>(frPtrs));
    b.put_i64(frPtrs + 8, static_cast<int64_t>(frPairs + 4) - static_cast<int64_t>(frPtrs + 8));
    b.put_bytes(frPairs + 0, {0xF3, 0x02, 0x00, 0x01});  // fileId 500
    b.put_bytes(frPairs + 4, {0x08, 0x04, 0x00, 0x01});  // fileId 777
    b.set_dynarray(2, 2, frPtrs);
    size_t ieTable = frPairs + 8;
    b.put_u32(ieTable, 1);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);
    b.ensure(400 + 64);
    b.set_dynarray(10, 64, 400);
    return b.d;
}

// One Items object (dataId@+40) whose +176 skin slot is an externalOffsets
// fixup to file index `skin_file_index`, object offset `skin_offset`; its +64
// icon slot is fileRefs index 0.
std::vector<uint8_t> item_pack(uint32_t data_id, uint32_t skin_file_index, uint32_t skin_offset) {
    PackBuilder b;
    size_t ieTable = kArrDescEnd;
    b.put_u32(ieTable, CONTENT_TYPE_ITEMS);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);
    size_t eoTable = ieTable + 16;
    b.put_u32(eoTable + 0, 176);
    b.put_u32(eoTable + 4, skin_file_index);
    b.set_dynarray(5, 1, eoTable);
    size_t fiTable = eoTable + 8;
    b.put_u32(fiTable, 64);
    b.set_dynarray(6, 1, fiTable);
    size_t cOff = 300;
    b.put_u32(cOff + 16, CONTENT_TYPE_ITEMS);
    b.put_u32(cOff + 40, data_id);
    b.put_u32(cOff + 64, 0);
    b.put_u32(cOff + 176, skin_offset);
    b.ensure(cOff + 288);
    b.set_dynarray(10, 288, cOff);
    return b.d;
}

// dataId of the first item_links() entry of `type`, 0 if none.
uint32_t first_link(uint32_t item_id, uint32_t type) {
    for (const auto& l : castlemist::cmap::item_links(item_id))
        if (l.type == type) return l.id;
    return 0;
}

// One pack of objects wired by in-pack (localOffsets) pointers. Each object is
// {type, dataId}; each link is {from object, field, to object}.
struct LocalGraph {
    struct Obj { uint32_t type, data_id; };
    struct Link { size_t from; uint32_t field; size_t to; };
    std::vector<Obj> objs;
    std::vector<Link> links;

    std::vector<uint8_t> build() const {
        constexpr uint32_t kObjSize = 288;
        PackBuilder b;
        size_t ieTable = kArrDescEnd;
        b.ensure(ieTable + 16 * objs.size());
        for (size_t i = 0; i < objs.size(); ++i) {
            b.put_u32(ieTable + 16 * i, objs[i].type);
            b.put_u32(ieTable + 16 * i + 4, static_cast<uint32_t>(i * kObjSize));
        }
        b.set_dynarray(3, static_cast<uint32_t>(objs.size()), ieTable);
        size_t loTable = ieTable + 16 * objs.size();
        for (size_t i = 0; i < links.size(); ++i)
            b.put_u32(loTable + 4 * i, static_cast<uint32_t>(links[i].from * kObjSize + links[i].field));
        b.set_dynarray(4, static_cast<uint32_t>(links.size()), loTable);
        size_t cOff = loTable + 4 * links.size() + 16;
        for (size_t i = 0; i < objs.size(); ++i) {
            b.put_u32(cOff + i * kObjSize + 16, objs[i].type);
            b.put_u32(cOff + i * kObjSize + 40, objs[i].data_id);
        }
        for (const Link& l : links)
            b.put_u32(cOff + l.from * kObjSize + l.field, static_cast<uint32_t>(l.to * kObjSize));
        uint32_t cLen = static_cast<uint32_t>(objs.size() * kObjSize);
        b.ensure(cOff + cLen);
        b.set_dynarray(10, cLen, cOff);
        return b.d;
    }
};

} // namespace

CM_TEST(content_map, keys_by_data_id_and_resolves_refs_through_the_shared_file_refs_table) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    // Object pack first, fileRefs pack second: resolution must not depend on order.
    cmap::build_from_packs({{20, 0, skin_pack(13497, 6506, 1)}, {10, 0, file_refs_pack()}});

    const std::vector<uint32_t>& fids = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, 6506);
    CHECK_EQ(fids.size(), size_t{1});
    if (!fids.empty()) CHECK_EQ(fids[0], 777u);  // fileRefs[1], not the raw index 1
    CHECK(cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, 13497).empty());  // +20 uid is not the chat-link id
    CHECK_EQ(cmap::content_base_id(cmap::CONTENT_TYPE_SKIN, 6506), 20u);
    cmap::clear();
}

CM_TEST(content_map, follows_an_items_skin_link_by_file_id_order_from_the_file_refs_pack) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    // fileIds 900 (fileRefs), 901 (skin), 902 (item); baseIds deliberately out of
    // order -- the link's file index counts fileIds, not baseIds.
    cmap::build_from_packs({{7, 902, item_pack(76158, 1, 0)},
                            {50, 901, skin_pack(13497, 6506, 1)},
                            {30, 900, file_refs_pack()}});

    CHECK_EQ(first_link(76158, cmap::CONTENT_TYPE_SKIN), 6506u);
    const std::vector<uint32_t>& icon = cmap::resolve_all(cmap::CONTENT_TYPE_ITEM, 76158);
    CHECK_EQ(icon.size(), size_t{1});
    if (!icon.empty()) CHECK_EQ(icon[0], 500u);
    CHECK_EQ(cmap::resolve(cmap::CONTENT_TYPE_SKIN, first_link(76158, cmap::CONTENT_TYPE_SKIN)), 777u);
    cmap::clear();
}

CM_TEST(content_map, follows_an_items_skin_link_to_a_skin_in_the_same_pack) {
    // Claw of the Khan-Ur (item 87109 -> skin 8051): skin in the item's own pack,
    // so +176 is a localOffsets pointer to the skin object, not an external fixup.
    namespace cmap = castlemist::cmap;
    cmap::clear();
    PackBuilder b;
    size_t ieTable = kArrDescEnd;
    b.ensure(ieTable + 32);
    b.put_u32(ieTable, CONTENT_TYPE_ITEMS);
    b.put_u32(ieTable + 16, CONTENT_TYPE_SKINS);
    b.put_u32(ieTable + 16 + 4, 288);  // skin object at content offset 288
    b.set_dynarray(3, 2, ieTable);
    size_t loTable = ieTable + 32;
    b.put_u32(loTable, 176);  // localOffsets: item+176 is an in-pack pointer
    b.set_dynarray(4, 1, loTable);
    size_t fiTable = loTable + 4;
    b.put_u32(fiTable, 288 + 48);  // skin's model slot
    b.set_dynarray(6, 1, fiTable);
    size_t cOff = 400;
    b.put_u32(cOff + 16, CONTENT_TYPE_ITEMS);
    b.put_u32(cOff + 40, 87109);
    b.put_u32(cOff + 176, 288);
    b.put_u32(cOff + 288 + 16, CONTENT_TYPE_SKINS);
    b.put_u32(cOff + 288 + 40, 8051);
    b.put_u32(cOff + 288 + 48, 1);
    b.ensure(cOff + 416);
    b.set_dynarray(10, 416, cOff);

    cmap::build_from_packs({{5, 0, b.d}, {10, 0, file_refs_pack()}});  // no fileIds needed in-pack
    CHECK_EQ(first_link(87109, cmap::CONTENT_TYPE_SKIN), 8051u);
    CHECK_EQ(cmap::resolve(cmap::CONTENT_TYPE_SKIN, 8051), 777u);
    cmap::clear();
}

CM_TEST(content_map, an_unlock_item_links_to_its_mount_skin) {
    // Dark Monarch Skyscale Skin (item 93703): +264 points at mount skin 292.
    namespace cmap = castlemist::cmap;
    cmap::clear();
    LocalGraph g;
    g.objs = {{CONTENT_TYPE_ITEMS, 93703}, {cmap::CONTENT_TYPE_MOUNT_SKIN, 292}};
    g.links = {{0, 264, 1}};
    cmap::build_from_packs({{5, 0, g.build()}, {10, 0, file_refs_pack()}});
    CHECK_EQ(first_link(93703, cmap::CONTENT_TYPE_MOUNT_SKIN), 292u);
    cmap::clear();
}

CM_TEST(content_map, a_container_item_links_to_the_skins_of_the_items_inside_it) {
    // Holographic Dragon Helm (container item 91359): +248 -> contents list ->
    // the heavy/light helm items -> their skins.
    namespace cmap = castlemist::cmap;
    cmap::clear();
    LocalGraph g;
    g.objs = {{CONTENT_TYPE_ITEMS, 91359}, {cmap::CONTENT_TYPE_CONTAINER, 0},
              {CONTENT_TYPE_ITEMS, 91284}, {CONTENT_TYPE_ITEMS, 91357},
              {CONTENT_TYPE_SKINS, 8826},  {CONTENT_TYPE_SKINS, 8817}};
    g.links = {{0, 248, 1}, {1, 64, 2}, {1, 88, 3}, {2, 176, 4}, {3, 176, 5}};
    cmap::build_from_packs({{5, 0, g.build()}, {10, 0, file_refs_pack()}});

    const auto& links = cmap::item_links(91359);
    CHECK_EQ(links.size(), size_t{2});
    if (links.size() == 2) {
        CHECK_EQ(links[0].id, 8826u);
        CHECK_EQ(links[0].via_item, 91284u);
        CHECK_EQ(links[1].id, 8817u);
        CHECK_EQ(links[1].via_item, 91357u);
    }
    CHECK_EQ(first_link(91284, cmap::CONTENT_TYPE_SKIN), 8826u);  // the inner items still resolve directly
    cmap::clear();
}

CM_TEST(content_map, skin_appearance_follows_relocation_or_legacy_variants) {
    namespace cmap = castlemist::cmap;
    constexpr uint64_t token = 0x00000348C28A32A3ull;
    cmap::clear();
    cmap::build_from_packs({
        {1, 0, skin_pack_with_token(1, 1, token, 208, false)},
        {2, 0, skin_pack_with_token(2, 1, token, 272, false, 2)},
        {3, 0, skin_pack_with_token(3, 1, token, 280, true, 2)},
        {4, 0, skin_pack_with_token(4, 1, token, 232)},  // another layout shift
        {5, 0, skin_pack_with_token(5, 1, 2)},          // placeholder
        {6, 0, skin_pack_with_token(6, 1, token, 144)},  // inside the header
    });
    for (uint32_t id = 1; id <= 4; ++id) CHECK_EQ(cmap::skin_token(id), token);
    CHECK_EQ(cmap::skin_token(5), 0ull);
    CHECK_EQ(cmap::skin_token(6), 0ull);
    cmap::clear();
}

namespace {

// A skin of type `skin_type` (+128) whose appearance block names two dyes, and the two colours (type 9) after it in
// the same pack. Colour 137 stores its shifts as cloth, metal, leather; the hue tells which is which.
std::vector<uint8_t> dyed_back_pack(uint32_t skin_id, uint32_t skin_type) {
    PackBuilder b;
    constexpr uint32_t kColor1 = 400, kColor2 = 560, kEnd = 720, kBlock = 216, kModels = 288;
    constexpr size_t ie = kArrDescEnd, fi = ie + 48, lo = fi + 16, content = 400;
    const uint32_t offs[3] = {0, kColor1, kColor2};
    for (size_t i = 0; i < 3; ++i) {
        b.put_u32(ie + 16 * i, i ? castlemist::cmap::CONTENT_TYPE_COLOR : CONTENT_TYPE_SKINS);
        b.put_u32(ie + 16 * i + 4, offs[i]);
    }
    b.ensure(ie + 48);
    b.set_dynarray(3, 3, ie);
    b.put_u32(fi, 48);
    for (uint32_t i = 0; i < 3; ++i) b.put_u32(fi + 4 + 4 * i, kModels + 32 * i + 8);
    b.set_dynarray(6, 4, fi);
    const uint32_t local[4] = {56, 136, kBlock + 8, kBlock + 8 + 16};   // the block, channels 0 and 2, models
    for (size_t i = 0; i < 4; ++i) b.put_u32(lo + 4 * i, local[i]);
    b.set_dynarray(4, 4, lo);
    // Three models: a Norn woman's (fileRefs index 1), a Norn man's (0) and a Charr's of either sex (1).
    b.put_i64(content + 56, kModels);
    b.put_u32(content + 64, 3);
    const uint32_t models[3][3] = {{3, 1, 1}, {3, 0, 0}, {1, 3, 1}};
    for (uint32_t i = 0; i < 3; ++i)
        for (uint32_t k = 0; k < 3; ++k) b.put_u32(content + kModels + 32 * i + 4 * k, models[i][k]);
    b.put_u32(content + 16, CONTENT_TYPE_SKINS);
    b.put_u32(content + 40, skin_id);
    b.put_u32(content + 48, 1);
    b.put_u32(content + 128, skin_type);
    b.put_i64(content + 136, kBlock);
    if (skin_type == 2) b.put_u32(content + kBlock, 2);         // back: on the body's bones
    b.put_i64(content + kBlock + 8, kColor1);
    b.put_i64(content + kBlock + 24, kColor2);
    b.put_u32(content + kBlock + 40, 3);   // channel 0: metal
    b.put_u32(content + kBlock + 48, skin_type == 0 ? 5 : 0);   // channel 2: material not said (armor: its slot)
    if (skin_type == 0) b.put_u32(content + kBlock + 52, 3);    // armor: its weight
    if (skin_type == 24) b.put_u32(content + kBlock + 72, 16);  // weapon: its type
    auto f32 = [&](size_t at, float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        b.put_u32(at, u);
    };
    auto color = [&](uint32_t at, uint32_t id, const std::vector<std::pair<uint32_t, float>>& shifts) {
        b.put_u32(content + at + 16, castlemist::cmap::CONTENT_TYPE_COLOR);
        b.put_u32(content + at + 40, id);
        b.put_i64(content + at + 48, at + 64);
        b.put_u32(content + at + 56, static_cast<uint32_t>(shifts.size()));
        for (size_t i = 0; i < shifts.size(); ++i) {
            const size_t e = content + at + 64 + 24 * i;
            f32(e, 128.0f + 5.0f);
            f32(e + 4, 128.0f);
            f32(e + 8, shifts[i].second);
            f32(e + 12, 64.0f);
            f32(e + 16, 256.0f);
            b.put_u32(e + 20, shifts[i].first);
        }
    };
    color(kColor1, 137, {{1, 10.0f}, {3, 30.0f}, {2, 20.0f}});
    color(kColor2, 315, {{2, 40.0f}, {1, 180.0f}});
    b.ensure(content + kEnd);
    b.set_dynarray(10, kEnd, content);
    return b.d;
}

} // namespace

// The sound script a record names as its own: a skin at 72, a creature at 224, a mount skin at 184.
CM_TEST(content_map, own_sound_scripts_by_object_and_by_model) {
    namespace cmap = castlemist::cmap;
    namespace t = castlemist::test;
    cmap::clear();
    t::PackWriter w;
    w.object_bytes = 256;
    // Files: 0 a weapon's model, 1 and 2 scripts, 3 a creature's model, 4 a mount's.
    const std::vector<uint32_t> files = {5000, 6001, 6002, 7000, 8000};
    const auto object = [](uint32_t type, uint32_t id, std::vector<std::pair<uint32_t, uint32_t>> files_at, uint32_t flags = 0) {
        t::PackObject o;
        o.type = type;
        o.uid = type * 1000 + id;
        o.data_id = id;
        o.files_at = std::move(files_at);
        o.words = {{16, type}, {0xE8, flags}};
        return o;
    };
    const uint32_t skin = cmap::CONTENT_TYPE_SKIN, creature = cmap::CONTENT_TYPE_CREATURE;
    cmap::build_from_packs({{1, 0, w.write({object(skin, 10, {{48, 0}, {72, 1}}), object(skin, 11, {{48, 0}}),
                                            object(creature, 20, {{224, 1}, {240, 3}}), object(creature, 21, {{224, 2}, {240, 3}}),
                                            object(creature, 22, {{224, 2}, {240, 3}}), object(creature, 23, {{224, 1}, {240, 3}}, 1),
                                            object(cmap::CONTENT_TYPE_MOUNT_SKIN, 30, {{48, 4}, {184, 2}})},
                                           {}, 310, files)}});
    const auto check = [&] {
        CHECK_EQ(cmap::own_sound(skin, 10), 6001u);
        CHECK_EQ(cmap::own_sound(skin, 11), 0u);
        CHECK_EQ(cmap::own_sound(creature, 20), 6001u);
        CHECK_EQ(cmap::own_sound(creature, 23), 0u);   // it says that it has none
        CHECK_EQ(cmap::own_sound(cmap::CONTENT_TYPE_MOUNT_SKIN, 30), 6002u);
        CHECK_EQ(cmap::own_sound(cmap::CONTENT_TYPE_ITEM, 10), 0u);
        CHECK(cmap::sound_of_model(5000) == (cmap::ModelSound{6001, skin}));
        CHECK(cmap::sound_of_model(7000) == (cmap::ModelSound{6002, creature}));   // two of three name it
        CHECK(cmap::sound_of_model(8000) == (cmap::ModelSound{6002, cmap::CONTENT_TYPE_MOUNT_SKIN}));
        CHECK(cmap::sound_of_model(9999) == cmap::ModelSound{});
        CHECK(cmap::sound_of_model(0) == cmap::ModelSound{});
    };
    check();
    const std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_own_sounds.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK_EQ(cmap::own_sound(skin, 10), 0u);
    CHECK(cmap::load(path));
    check();
    cmap::clear();
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path(path), ec);
}

// Alita's cape (skin 10084): the API gives no dye slots for backs, so its own dyes come from the dat.
CM_TEST(content_map, a_back_items_own_dyes_by_material_index_and_in_the_cache) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{1, 0, dyed_back_pack(10084, 2)}, {2, 0, dyed_back_pack(77, 0)},
                           {3, 0, dyed_back_pack(500, 24)}, {4, 0, file_refs_pack()}});
    const auto check = [] {
        const std::vector<cmap::BackDye>& d = cmap::back_dyes(10084);
        CHECK_EQ(d.size(), size_t{2});
        if (d.size() != 2) return;
        CHECK_EQ(d[0].slot, 0u);
        CHECK_EQ(d[0].color_id, 137u);
        CHECK_EQ(d[0].material, 3u);
        CHECK_EQ(d[0].shift.hue, 30.0f);   // metal's, though it is stored second
        CHECK_EQ(d[0].shift.brightness, 5.0f);
        CHECK_EQ(d[0].shift.saturation, 0.5f);
        CHECK_EQ(d[0].shift.lightness, 2.0f);
        CHECK_EQ(d[1].slot, 2u);
        CHECK_EQ(d[1].color_id, 315u);
        CHECK_EQ(d[1].shift.hue, 180.0f);  // no material said: cloth's
        // Its models go by their race and sex tags, not by their place in the list.
        CHECK_EQ(cmap::back_models(10084).size(), size_t{3});
        CHECK_EQ(cmap::back_model(10084, "NornFemale"), 777u);
        CHECK_EQ(cmap::back_model(10084, "NornMale"), 500u);
        CHECK_EQ(cmap::back_model(10084, "CharrMale"), 777u);    // "either"
        CHECK_EQ(cmap::back_model(10084, "CharrFemale"), 777u);
        CHECK_EQ(cmap::back_model(10084, "HumanMale"), 0u);      // none for the race
        CHECK_EQ(cmap::back_model(10084, "Norn"), 0u);
        // What each skin is: the back, and an armor piece whose block has a weight.
        CHECK_EQ(cmap::skin_facts().size(), size_t{3});
        CHECK_EQ(int{cmap::skin_facts().at(10084).type}, int{cmap::SkinFacts::kBack});
        CHECK_EQ(int{cmap::skin_facts().at(10084).part}, int{cmap::SkinFacts::kOnBodyBones});
        CHECK(cmap::back_on_body(10084, 0) == true);
        CHECK(cmap::back_on_body(0, 777) == true);    // by its model
        CHECK(!cmap::back_on_body(0, 778).has_value());
        CHECK(!cmap::back_on_body(77, 0).has_value());   // no back item
        CHECK_EQ(int{cmap::skin_facts().at(77).type}, int{cmap::SkinFacts::kArmor});
        CHECK_EQ(int{cmap::skin_facts().at(77).part}, 5);      // boots
        CHECK_EQ(int{cmap::skin_facts().at(77).weight}, 3);    // heavy
        CHECK_EQ(int{cmap::skin_facts().at(500).type}, int{cmap::SkinFacts::kWeapon});
        CHECK_EQ(int{cmap::skin_facts().at(500).part}, 16);    // a shield
    };
    check();
    CHECK(cmap::back_dyes(77).empty());   // armor holds other things there
    CHECK(cmap::back_models(77).empty());
    {   // the other sex of the race when its own is not listed; "either" before that
        using M = cmap::BackModel;
        CHECK_EQ(cmap::pick_back_model({M{0, 1, 11}, M{2, 0, 12}}, "AsuraMale"), 11u);
        CHECK_EQ(cmap::pick_back_model({M{0, 1, 11}, M{0, 3, 13}}, "AsuraMale"), 13u);
        CHECK_EQ(cmap::pick_back_model({M{0, 3, 13}, M{0, 0, 14}}, "AsuraMale"), 14u);
        CHECK_EQ(cmap::pick_back_model({}, "AsuraMale"), 0u);
    }
    CHECK(cmap::back_dyes(1).empty());

    const std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_back.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK(cmap::back_dyes(10084).empty());
    CHECK(cmap::back_models(10084).empty());
    CHECK(cmap::skin_facts().empty());
    CHECK(cmap::load(path));
    check();
    cmap::clear();
    {   // a cache from before the facts were in it is built again
        std::fstream old(std::filesystem::path(path), std::ios::binary | std::ios::in | std::ios::out);
        CHECK(old.write("GCBN", 4).good());
    }
    CHECK_FALSE(cmap::load(path));
    std::filesystem::remove(path);
}

namespace {

// An armor skin with one effect and a list of two, and the effects after it: a group that names the model and itself,
// the model (fileRefs index 1), and a change of the piece's glow that ends on its second key.
std::vector<uint8_t> glowing_skin_pack(uint32_t skin_id) {
    PackBuilder b;
    constexpr uint32_t kBlock = 216, kGroup = 360, kModel = 440, kGlow = 624, kEnd = 1040;
    constexpr size_t ie = kArrDescEnd, fi = ie + 64, lo = fi + 8, content = 500;
    const uint32_t offs[4] = {0, kGroup, kModel, kGlow};
    for (size_t i = 0; i < 4; ++i) {
        b.put_u32(ie + 16 * i, i ? 183u : CONTENT_TYPE_SKINS);
        b.put_u32(ie + 16 * i + 4, offs[i]);
        b.put_u32(content + offs[i] + 16, i ? 183u : CONTENT_TYPE_SKINS);
    }
    b.ensure(ie + 64);
    b.set_dynarray(3, 4, ie);
    b.put_u32(fi, kModel + 120);
    b.set_dynarray(6, 1, fi);
    const std::pair<uint32_t, uint32_t> local[] = {{136, kBlock}, {kBlock + 40, 296}, {kBlock + 56, 312}, {296, kGroup}, {312, kModel}, {328, kGlow},
                                                   {kGroup + 64, kModel}, {kGroup + 72, kGroup}, {kGlow + 168, 832}, {896, 920}, {928, 944}, {944, 976},
                                                   {992, 1024}, {1016, 1028}};
    for (size_t i = 0; i < std::size(local); ++i) {
        b.put_u32(lo + 4 * i, local[i].first);
        b.put_i64(content + local[i].first, local[i].second);
    }
    b.set_dynarray(4, static_cast<uint32_t>(std::size(local)), lo);
    const auto f32 = [&](size_t at, float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        b.put_u32(at, u);
    };
    b.put_u32(content + 40, skin_id);
    b.put_i64(content + kBlock, 0x123456789);
    b.put_u32(content + kBlock + 64, 2);
    b.put_u32(content + 304, 1);   // the one: only in combat
    b.put_u32(content + 320, 5);   // the list: once in combat, then out of combat
    b.put_u32(content + 336, 2);
    b.put_u32(content + kGroup + 40, 1);
    b.put_u32(content + kModel + 40, 6);
    b.put_i64(content + kModel + 96, 0x2222);
    b.put_u32(content + kModel + 120, 1);
    b.put_i64(content + kModel + 136, 0x3333);
    f32(content + kModel + 152, 0.25f);
    f32(content + kModel + 164, 0.8f);
    b.put_u32(content + kGlow + 40, 5);
    b.put_u32(content + kGlow + 176, 1);
    b.put_u32(content + 904, 1);
    b.put_u32(content + 920, 0x3003D255);
    b.put_u32(content + 952, 2);
    b.put_u32(content + 1024, 0x191919);
    b.put_u32(content + 1028, 0x2D2D2D);
    b.ensure(content + kEnd);
    b.set_dynarray(10, kEnd, content);
    return b.d;
}

} // namespace

CM_TEST(content_map, what_an_armor_skin_shows_and_when) {
    namespace cmap = castlemist::cmap;
    using E = cmap::ArmorEffect;
    cmap::clear();
    cmap::build_from_packs({{1, 0, glowing_skin_pack(6487)}, {2, 0, dyed_back_pack(77, 0)}, {4, 0, file_refs_pack()}});
    const auto check = [] {
        const std::vector<E>& e = cmap::armor_effects(6487);
        CHECK_EQ(e.size(), size_t{3});
        if (e.size() != 3) return;
        CHECK(e[0] == (E{E::kInCombat, 777, 0x2222, 0x3333, 0.25f, 0.8f, 0}));
        CHECK(e[1] == (E{E::kInCombat | E::kOnce, 777, 0x2222, 0x3333, 0.25f, 0.8f, 0}));
        CHECK(e[2] == (E{E::kOutOfCombat, 0, 0, 0, 1, 1, 0x2D2D2D}));
        CHECK_EQ(cmap::armor_effects_of(0x123456789).size(), size_t{3});
        CHECK(cmap::armor_effects(77).empty());
        CHECK(cmap::armor_effects_of(0).empty());
    };
    check();
    const std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_armor_effects.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK(cmap::armor_effects(6487).empty());
    CHECK(cmap::load(path));
    check();
    cmap::clear();
    std::filesystem::remove(path);
}

namespace {

// A weapon skin with a step of its own and three entries around the character, an emote with one effect, and the model
// (fileRefs index 1) all of them show.
std::vector<uint8_t> glowing_weapon_pack(uint32_t skin_id, uint32_t emote_id, uint32_t effect_flags = 2) {
    PackBuilder b;
    constexpr uint32_t kBlock = 216, kList = 300, kEmote = 400, kShown = 480, kModel = 544, kEnd = 720;
    constexpr size_t ie = kArrDescEnd, fi = ie + 48, lo = fi + 8, content = 400;
    const std::pair<uint32_t, uint32_t> objs[3] = {{CONTENT_TYPE_SKINS, 0}, {19, kEmote}, {183, kModel}};
    for (size_t i = 0; i < 3; ++i) {
        b.put_u32(ie + 16 * i, objs[i].first);
        b.put_u32(ie + 16 * i + 4, objs[i].second);
        b.put_u32(content + objs[i].second + 16, objs[i].first);
    }
    b.ensure(ie + 48);
    b.set_dynarray(3, 3, ie);
    b.put_u32(fi, kModel + 120);
    b.set_dynarray(6, 1, fi);
    const std::pair<uint32_t, uint32_t> local[] = {{136, kBlock}, {kBlock + 32, kModel}, {kBlock + 56, kList}, {kList, kModel}, {kList + 24 + 8, kModel},
                                                   {kList + 48, kModel}, {kEmote + 64, kShown}, {kShown, kModel}};
    for (size_t i = 0; i < std::size(local); ++i) {
        b.put_u32(lo + 4 * i, local[i].first);
        b.put_i64(content + local[i].first, local[i].second);
    }
    b.set_dynarray(4, static_cast<uint32_t>(std::size(local)), lo);
    const auto f32 = [&](size_t at, float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        b.put_u32(at, u);
    };
    b.put_u32(content + 40, skin_id);
    b.put_u32(content + 128, castlemist::cmap::SkinFacts::kWeapon);
    b.put_u32(content + kBlock + 64, 3);
    b.put_u32(content + kList + 16, 0x181b);
    b.put_u32(content + kList + 24 + 16, 0x189c);
    b.put_u32(content + kList + 48 + 16, 0x081d);   // only in a state nobody has named
    b.put_u32(content + kEmote + 40, emote_id);
    b.put_i64(content + kEmote + 56, 0x5555);
    b.put_u32(content + kEmote + 72, 1);
    b.put_u32(content + kShown + 8, 1500);
    b.put_u32(content + kShown + 16, 2);
    f32(content + kShown + 28, -40);
    b.put_u32(content + kShown + 36, 1);
    b.put_u32(content + kShown + 40, 3);
    b.put_u32(content + kModel + 40, 6);
    b.put_u32(content + kModel + 56, effect_flags);
    b.put_u32(content + kModel + 84, 2000);
    b.put_i64(content + kModel + 96, 0x2222);
    b.put_u32(content + kModel + 120, 1);
    b.put_i64(content + kModel + 136, 0x3333);
    f32(content + kModel + 152, 0.5f);
    f32(content + kModel + 164, 2);
    b.ensure(content + kEnd);
    b.set_dynarray(10, kEnd, content);
    return b.d;
}

} // namespace

// The rule of an emote's effect says that it fades at the end (2). That it stays where it began is the effect's own flag:
// a cup in a moving hand has the first and not the second.
CM_TEST(content_map, an_emotes_cup_goes_along_with_the_hand) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{1, 0, glowing_weapon_pack(4680, 354, 0)}, {4, 0, file_refs_pack()}});
    const std::vector<cmap::ShownEffect>& cup = cmap::emote_effects(0x5555);
    CHECK_EQ(cup.size(), size_t{1});
    CHECK(!cup.empty() && cup[0].fades && !cup[0].stays);
    cmap::clear();
}

CM_TEST(content_map, what_a_weapon_and_an_emote_show) {
    namespace cmap = castlemist::cmap;
    using A = cmap::ArmorEffect;
    using S = cmap::ShownEffect;
    cmap::clear();
    cmap::build_from_packs({{1, 0, glowing_weapon_pack(4680, 354)}, {4, 0, file_refs_pack()}});
    const auto check = [] {
        S step;
        step.shows = {0, 777, 0x2222, 0x3333, 0.5f, 2, 0};
        step.stays = true;
        step.pause_ms = 2000;
        CHECK(cmap::weapon_steps(4680) == std::vector<S>{step});
        S main = step, off = step;
        main.shows.when = A::kInCombat;
        off.shows.when = A::kOutOfCombat;
        off.off_hand = true;
        off.races = S::kHuman;
        CHECK(cmap::weapon_effects(4680) == (std::vector<S>{main, off}));
        S emote = step;
        emote.shows.when = A::kOnce;
        emote.fades = true;
        emote.length_ms = 1500;
        emote.offset = {0, 0, -40};
        emote.races = S::kCharr;
        CHECK(cmap::emote_effects(0x5555) == std::vector<S>{emote});
        CHECK(cmap::weapon_effects(1).empty());
        CHECK(cmap::emote_effects(0x5556).empty());
        CHECK(cmap::fixed_effect(cmap::FixedEffect::DustSand).empty());
    };
    check();
    const std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_shown_effects.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK(cmap::weapon_steps(4680).empty());
    CHECK(cmap::load(path));
    check();
    cmap::clear();
    std::filesystem::remove(path);
}

namespace {

// An emote with two effects: a sound (kind 0) that fires one cue of a script, and a model (kind 6) with a script of its
// own that starts a second later.
std::vector<uint8_t> sounding_emote_pack() {
    PackBuilder b;
    constexpr uint32_t kList = 96, kSound = 200, kCues = kSound + 136, kModel = 344, kCue = 552, kEnd = 616;
    constexpr size_t ie = kArrDescEnd, fi = ie + 64, lo = fi + 12, content = 400;
    const std::pair<uint32_t, uint32_t> objs[4] = {{19, 0}, {183, kSound}, {183, kModel}, {107, kCue}};
    for (size_t i = 0; i < 4; ++i) {
        b.put_u32(ie + 16 * i, objs[i].first);
        b.put_u32(ie + 16 * i + 4, objs[i].second);
        b.put_u32(content + objs[i].second + 16, objs[i].first);
    }
    b.ensure(ie + 64);
    b.set_dynarray(3, 4, ie);
    const uint32_t files[] = {kSound + 112, kModel + 104, kModel + 120};
    for (size_t i = 0; i < 3; ++i) b.put_u32(fi + 4 * i, files[i]);
    b.set_dynarray(6, 3, fi);
    const std::pair<uint32_t, uint32_t> local[] = {{64, kList}, {kList, kSound}, {kList + 48, kModel}, {kSound + 120, kCues}, {kCues, kCue}};
    for (size_t i = 0; i < std::size(local); ++i) {
        b.put_u32(lo + 4 * i, local[i].first);
        b.put_i64(content + local[i].first, local[i].second);
    }
    b.set_dynarray(4, static_cast<uint32_t>(std::size(local)), lo);
    b.put_u32(content + 40, 354);
    b.put_i64(content + 56, 0x5555);
    b.put_u32(content + 72, 2);
    b.put_u32(content + kList + 16, 2);   // when, as in glowing_weapon_pack
    b.put_u32(content + kList + 48 + 16, 2);
    b.put_u32(content + kSound + 112, 0);
    b.put_u32(content + kSound + 128, 1);
    b.put_u32(content + kModel + 40, 6);
    b.put_u32(content + kModel + 104, 0);
    b.put_u32(content + kModel + 120, 1);
    b.put_u32(content + kModel + 168, 1000);
    b.put_i64(content + kCue + 40, 0x7777);
    const float late = 0.5f;
    uint32_t bits;
    std::memcpy(&bits, &late, 4);
    b.put_u32(content + kCue + 48, bits);
    b.ensure(content + kEnd);
    b.set_dynarray(10, kEnd, content);
    return b.d;
}

} // namespace

CM_TEST(content_map, what_an_emote_sounds_like) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{1, 0, sounding_emote_pack()}, {4, 0, file_refs_pack()}});
    const auto check = [] {
        const std::vector<cmap::ShownSound>& s = cmap::emote_sounds(0x5555);
        CHECK_EQ(s.size(), size_t{2});
        if (s.size() != 2) return;
        CHECK(!s[0].by.shows.file && s[0].script == 500 && s[0].delay_ms == 0);   // it is only a sound
        CHECK((s[0].cues == std::vector<std::pair<uint64_t, float>>{{0x7777, 0.5f}}));
        CHECK(s[1].by.shows.file == 777 && s[1].script == 500 && s[1].cues.empty() && s[1].delay_ms == 1000);
        CHECK_EQ(cmap::emote_effects(0x5555).size(), size_t{1});   // a sound is nothing to see
        CHECK(cmap::emote_sounds(0x5556).empty());
    };
    check();
    const std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_emote_sounds.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK(cmap::emote_sounds(0x5555).empty());
    CHECK(cmap::load(path));
    check();
    cmap::clear();
    std::filesystem::remove(path);
}

namespace {

// An outfit (type 51) with `count` said at +80 and three pointers in its array: a skin in the pack after the fileRefs
// one, a skin in its own pack, and an object that is no skin.
std::vector<uint8_t> outfit_pack(uint32_t outfit_id, uint32_t count) {
    PackBuilder b;
    constexpr uint32_t kSkin = 144, kOther = 304, kEnd = 400, kArray = 96;
    constexpr size_t ie = kArrDescEnd, lo = ie + 48, eo = lo + 12, content = 400;
    const std::pair<uint32_t, uint32_t> objs[3] = {{castlemist::cmap::CONTENT_TYPE_OUTFIT, 0}, {CONTENT_TYPE_SKINS, kSkin},
                                                   {CONTENT_TYPE_ITEMS, kOther}};
    for (size_t i = 0; i < 3; ++i) {
        b.put_u32(ie + 16 * i, objs[i].first);
        b.put_u32(ie + 16 * i + 4, objs[i].second);
    }
    b.ensure(ie + 48);
    b.set_dynarray(3, 3, ie);
    const uint32_t local[3] = {72, kArray + 8, kArray + 16};
    for (size_t i = 0; i < 3; ++i) b.put_u32(lo + 4 * i, local[i]);
    b.set_dynarray(4, 3, lo);
    b.put_u32(eo, kArray);
    b.put_u32(eo + 4, 1);   // one file after the fileRefs pack
    b.set_dynarray(5, 1, eo);
    b.put_u32(content + 16, castlemist::cmap::CONTENT_TYPE_OUTFIT);
    b.put_u32(content + 40, outfit_id);
    b.put_i64(content + 72, kArray);
    b.put_u32(content + 80, count);
    b.put_i64(content + kArray, 0);
    b.put_i64(content + kArray + 8, kSkin);
    b.put_i64(content + kArray + 16, kOther);
    b.put_u32(content + kSkin + 16, CONTENT_TYPE_SKINS);
    b.put_u32(content + kSkin + 40, 1212);
    b.put_u32(content + kOther + 16, CONTENT_TYPE_ITEMS);
    b.put_u32(content + kOther + 40, 5);
    b.ensure(content + kEnd);
    b.set_dynarray(10, kEnd, content);
    return b.d;
}

} // namespace

CM_TEST(content_map, an_outfit_names_its_skins_and_their_dyes_by_material) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{1, 902, outfit_pack(20, 3)}, {2, 901, dyed_back_pack(77, 0)}, {3, 900, file_refs_pack()},
                           {4, 903, outfit_pack(21, 0)}, {5, 904, outfit_pack(22, 4000000000u)}});
    const auto check = [] {
        CHECK(cmap::outfit_skins(20) == (std::vector<uint32_t>{77, 1212}));   // the item is left out
        CHECK_EQ(cmap::outfits().size(), size_t{1});                          // no skins, or a count past the record
        CHECK(cmap::outfit_skins(21).empty());
        CHECK(cmap::outfit_skins(22).empty());
        const std::vector<cmap::SkinDye>& d = cmap::outfit_dyes(77);
        CHECK_EQ(d.size(), size_t{2});
        if (d.size() != 2) return;
        CHECK_EQ(d[0].slot, 0u);
        CHECK_EQ(d[0].color_id, 137u);
        CHECK_EQ(d[0].shifts[0].hue, 10.0f);   // cloth, leather, metal, whatever order they are stored in
        CHECK_EQ(d[0].shifts[1].hue, 20.0f);
        CHECK_EQ(d[0].shifts[2].hue, 30.0f);
        CHECK_EQ(d[0].shifts[3].hue, 10.0f);   // no fur: the first
        CHECK_EQ(d[1].slot, 2u);
        CHECK_EQ(d[1].color_id, 315u);
        CHECK_EQ(d[1].shifts[0].hue, 180.0f);
        CHECK(cmap::outfit_dyes(1212).empty());
    };
    check();

    const std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_outfit.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK(cmap::outfits().empty());
    CHECK(cmap::outfit_dyes(77).empty());
    CHECK(cmap::load(path));
    check();
    cmap::clear();
    // A cache in another format, older or another branch's, is built again.
    for (const char* magic : {"GCAN", "GCBN", "GCCN", "GCDN", "GCEN"}) {
        {
            std::fstream old(std::filesystem::path(path), std::ios::binary | std::ios::in | std::ios::out);
            CHECK(old.write(magic, 4).good());
        }
        CHECK_FALSE(cmap::load(path));
    }
    // The skin alone, in no outfit: its dyes are not kept.
    cmap::build_from_packs({{2, 901, dyed_back_pack(77, 0)}, {3, 900, file_refs_pack()}});
    CHECK(cmap::outfit_dyes(77).empty());
    cmap::clear();
    std::filesystem::remove(path);
}

CM_TEST(content_map, cmap_skin_token_recorded) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{20, 0, skin_pack_with_token(517, 1, 0x00000348C28A32A3ull)}, {10, 0, file_refs_pack()}});
    CHECK_EQ(cmap::skin_token(517), 0x00000348C28A32A3ull);
    CHECK_EQ(cmap::skin_token(999), 0ull);

    std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_token.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK_EQ(cmap::skin_token(517), 0ull);
    CHECK(cmap::load(path));
    CHECK_EQ(cmap::skin_token(517), 0x00000348C28A32A3ull);
    cmap::clear();
    // Every older cache is refused, whatever its payload: one written before a fix can have an
    // empty token table (GC9N) or no file names (GCAN).
    for (const char* magic : {"GC2N", "GC3N", "GC4N", "GC5N", "GC6N", "GC7N", "GC8N", "GC9N", "GCAN", "GCBN", "GCCN", "GCDN",
                              "GCEN", "GCFN", "GCGN", "GCHN", "GCIN", "GCJN"}) {
        {
            std::fstream old(std::filesystem::path(path), std::ios::binary | std::ios::in | std::ios::out);
            CHECK(old.write(magic, 4).good());
        }
        CHECK_FALSE(cmap::load(path));
    }
    std::filesystem::remove(path);
}

// Armor facts in one pack: two colours (ids 67, 19), a type-378 sibling record (uid 223),
// armor skins 1001 (helm, heavy, dyes 67 + 19, sibling 223), 1002 (coat) and 1003 (boots),
// weapon skin 1004, a type-317 list naming all four, and achievement 500 -> item 600 ->
// the three armor skins. Offsets as measured on the live game (2026-12-21).
std::vector<uint8_t> armor_pack() {
    PackBuilder b;
    struct Obj {
        uint32_t off, type, id;
    };
    const Obj objs[] = {{64, 9, 67},      {128, 9, 19},     {192, 378, 0},    {256, 66, 1001}, {592, 66, 1002},
                        {928, 66, 1003},  {1264, 66, 1004}, {1600, 317, 0},   {1936, 0, 500},  {2000, 35, 600}};
    constexpr size_t ie = kArrDescEnd, lo = ie + 16 * std::size(objs), content = lo + 4 * 40;
    uint32_t relocs = 0;
    auto pointer = [&](uint32_t at, uint32_t target) {
        b.put_u32(lo + 4 * relocs++, at);
        b.put_i64(content + at, target);
    };
    for (size_t i = 0; i < std::size(objs); ++i) {
        const Obj& o = objs[i];
        b.put_u32(ie + 16 * i, o.type);
        b.put_u32(ie + 16 * i + 4, o.off);
        if (o.type == 317) continue;  // headerless: a GUID, then entries
        b.put_u32(content + o.off + 16, o.type);
        b.put_u32(content + o.off + 40, o.id);
    }
    b.put_u32(content + 192 + 20, 223);
    const uint32_t skins[] = {256, 592, 928, 1264};
    const uint32_t slots[] = {3, 0, 5, 0};
    for (size_t i = 0; i < 4; ++i) {
        const uint32_t s = skins[i], block = s + 216;
        b.put_u32(content + s + 128, i == 3 ? 24 : 0);  // skin type: 0 armor, 24 weapon
        pointer(s + 136, block);
        b.put_i64(content + block, static_cast<int64_t>(0x00000348C28A32A3ull + i));
        b.put_u32(content + block + 48, slots[i]);
        b.put_u32(content + block + 52, 3);
    }
    b.put_u32(content + 256 + 84, 32);  // the helm is a norn piece
    pointer(256 + 120, 192);
    pointer(256 + 216 + 8, 64);
    pointer(256 + 216 + 16, 128);
    for (uint32_t g = 0; g < 16; ++g) b.put_bytes(content + 1600 + g, {static_cast<uint8_t>(0xA0 + g)});
    for (uint32_t i = 0; i < 4; ++i) {
        b.put_u32(content + 1600 + 96 + 64 * i, CONTENT_TYPE_SKINS);
        pointer(1600 + 104 + 64 * i, skins[i]);
    }
    pointer(1936 + 48, 2000);
    for (uint32_t i = 0; i < 3; ++i) pointer(2000 + 176 + 8 * i, skins[i]);
    b.set_dynarray(3, static_cast<uint32_t>(std::size(objs)), ie);
    b.set_dynarray(4, relocs, lo);
    b.ensure(content + 2256);
    b.set_dynarray(10, 2256, content);
    return b.d;
}

CM_TEST(content_map, armor_facts_lists_and_achievements_are_recorded_and_cached) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{20, 0, armor_pack()}});
    auto check = [] {
        CHECK_EQ(cmap::armor_skins().size(), size_t{3});
        const cmap::ArmorSkinFacts* helm = cmap::armor_skin(1001);
        CHECK(helm != nullptr);
        if (helm) {
            CHECK_EQ(int{helm->slot}, 3);
            CHECK_EQ(int{helm->weight}, 3);
            CHECK_EQ(helm->token, 0x00000348C28A32A3ull);
            CHECK_EQ(helm->default_dyes[0], 67u);
            CHECK_EQ(helm->default_dyes[1], 19u);
            CHECK_EQ(helm->default_dyes[2], 0u);
            CHECK_EQ(helm->sibling, 223u);
            CHECK_EQ(int{helm->races}, int{cmap::kRaceNorn});
        }
        const cmap::ArmorSkinFacts* boots = cmap::armor_skin(1003);
        CHECK(boots && boots->slot == 5 && boots->sibling == 0 && boots->races == 0);
        CHECK(cmap::armor_skin(1004) == nullptr);  // a weapon skin
        CHECK_EQ(cmap::skin_token(1004), 0x00000348C28A32A6ull);
        CHECK_EQ(cmap::skin_lists().size(), size_t{1});
        if (!cmap::skin_lists().empty()) {
            const cmap::SkinList& l = cmap::skin_lists()[0];
            CHECK_EQ(int{l.guid[0]}, 0xA0);
            CHECK_EQ(int{l.guid[15]}, 0xAF);
            CHECK(l.skins == (std::vector<uint32_t>{1001, 1002, 1003}));  // the weapon skin is left out
        }
        CHECK_EQ(cmap::achievement_skins().size(), size_t{1});
        if (!cmap::achievement_skins().empty()) {
            CHECK_EQ(cmap::achievement_skins()[0].achievement, 500u);
            CHECK(cmap::achievement_skins()[0].skins == (std::vector<uint32_t>{1001, 1002, 1003}));
        }
        CHECK_EQ(cmap::item_links(600).size(), size_t{3});
    };
    check();

    // The cache keeps them, and a cache from before them (GCAN, GCBN) is refused so it is rebuilt.
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_cmap_armor.bin";
    cmap::set_revision("cmrev1:A");
    CHECK(cmap::save(path.wstring()));
    cmap::clear();
    CHECK(cmap::armor_skins().empty());
    CHECK(cmap::load(path.wstring(), "cmrev1:A"));
    check();
    cmap::clear();
    {
        std::fstream old(path, std::ios::binary | std::ios::in | std::ios::out);
        CHECK(old.write("GCAN", 4).good());
    }
    CHECK_FALSE(cmap::load(path.wstring()));
    CHECK(cmap::armor_skins().empty());
    cmap::clear();
    std::filesystem::remove(path);
}

namespace {

std::string read_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
void write_bytes(const std::filesystem::path& p, const std::string& bytes) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}
// The cache's checksum (FNV-1a 64) of the first `n` bytes, then of the revision text.
uint64_t cache_sum(const std::string& bytes, size_t n, const std::string& revision = "cmrev1:A") {
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<uint8_t>(bytes[i])) * 0x100000001b3ull;
    for (char c : revision) h = (h ^ static_cast<uint8_t>(c)) * 0x100000001b3ull;
    return h;
}

}  // namespace

// Review 2026-12-21: a cache cut or changed in the middle but with a good revision trailer
// was accepted, with whatever records had been read. Now any damage fails the whole load
// and leaves the map as it was, so the caller rebuilds from the dat.
CM_TEST(content_map, a_damaged_cache_with_a_good_trailer_is_refused_whole) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{20, 0, armor_pack()}});
    cmap::set_revision("cmrev1:A");
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_cmap_damaged.bin";
    CHECK(cmap::save(path.wstring()));
    const std::string good = read_bytes(path);
    const size_t trailer = std::string("cmrev1:A").size() + 8;  // revision, length, tag
    CHECK(good.size() > trailer + 8 + 64);
    if (good.size() <= trailer + 8 + 64) return;
    const size_t sum_at = good.size() - trailer - 8;
    cmap::clear();

    auto refused = [&](const std::string& bytes, const char* what) {
        write_bytes(path, bytes);
        const bool loaded = cmap::load(path.wstring(), "cmrev1:A");
        if (loaded) std::printf("\n  accepted: %s\n", what);
        CHECK_FALSE(loaded);
        CHECK(cmap::armor_skins().empty());  // nothing of it was kept
        CHECK(cmap::skin_lists().empty());
        CHECK_EQ(cmap::skin_token(1001), 0ull);
        CHECK(cmap::revision().empty());
        cmap::clear();
    };
    auto resum = [&](std::string bytes, size_t at) {  // a damaged body under a checksum that matches it
        const uint64_t sum = cache_sum(bytes, at);
        std::memcpy(bytes.data() + at, &sum, 8);
        return bytes;
    };

    std::string b = good;
    b[sum_at / 2] = static_cast<char>(b[sum_at / 2] ^ 0x40);
    refused(b, "one changed byte");
    b = good;
    b.erase(sum_at / 2, 16);
    refused(b, "sixteen bytes missing from the middle");
    b = good;
    b.erase(40, sum_at - 40);  // most of the records gone, the checksum and trailer kept
    refused(b, "the records cut off");
    // The same damage with a checksum made to match: the records must still add up.
    b = good;
    b.erase(sum_at - 4, 4);
    refused(resum(b, sum_at - 4), "a short last record");
    b = good;
    b.insert(sum_at, 4, '\0');
    refused(resum(b, sum_at + 4), "bytes after the last record");
    b = good;
    const uint32_t huge = 0x7FFFFFFF;
    std::memcpy(b.data() + 4, &huge, 4);  // the first count
    refused(resum(b, sum_at), "a count the file cannot hold");

    // The checksum covers the revision: a cache relabelled for another archive is refused.
    b = good;
    b[good.size() - 9] = 'B';  // "cmrev1:A" -> "cmrev1:B"
    write_bytes(path, b);
    CHECK_FALSE(cmap::load(path.wstring(), "cmrev1:B"));
    CHECK_FALSE(cmap::load(path.wstring()));
    CHECK(cmap::armor_skins().empty());
    cmap::clear();

    write_bytes(path, good);  // and the untouched cache still loads
    CHECK(cmap::load(path.wstring(), "cmrev1:A"));
    CHECK_EQ(cmap::armor_skins().size(), size_t{3});
    cmap::clear();
    std::filesystem::remove(path);
}

// 2026-12-22: branches had caches of their own under the same magics (GCBN to GCEN). The merged one keeps
// the sections of all under a new magic, and refuses every older one even when its checksum is right.
CM_TEST(content_map, one_cache_holds_armor_and_back_items_and_older_magics_are_refused) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{20, 0, armor_pack()}, {21, 0, dyed_back_pack(10084, 2)}, {22, 0, file_refs_pack()}});
    cmap::set_revision("cmrev1:A");
    const auto check = [] {
        CHECK_EQ(cmap::armor_skins().size(), size_t{3});
        CHECK_EQ(cmap::skin_lists().size(), size_t{1});
        CHECK_EQ(cmap::achievement_skins().size(), size_t{1});
        CHECK_EQ(cmap::back_dyes(10084).size(), size_t{2});
        CHECK_EQ(cmap::back_model(10084, "NornFemale"), 777u);
        const cmap::ArmorSkinFacts* helm = cmap::armor_skin(1001);
        CHECK(helm && helm->default_dyes[0] == 67u);
    };
    check();
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_cmap_magics.bin";
    CHECK(cmap::save(path.wstring()));
    const std::string good = read_bytes(path);
    cmap::clear();
    CHECK(cmap::load(path.wstring(), "cmrev1:A"));
    check();
    cmap::clear();
    const size_t trailer = std::string("cmrev1:A").size() + 8;
    CHECK(good.size() > trailer + 8);
    if (good.size() <= trailer + 8) return;
    const size_t sum_at = good.size() - trailer - 8;
    CHECK_EQ(good.substr(0, 4), std::string("GCKN"));
    for (const char* magic : {"GC2N", "GC3N", "GC4N", "GC5N", "GC6N", "GC7N", "GC8N", "GC9N", "GCAN", "GCBN", "GCCN", "GCDN", "GCEN", "GCFN", "GCGN", "GCHN", "GCIN", "GCJN"}) {
        std::string b = good;
        b.replace(0, 4, magic);
        const uint64_t sum = cache_sum(b, sum_at);
        std::memcpy(b.data() + sum_at, &sum, 8);
        write_bytes(path, b);
        CHECK_FALSE(cmap::load(path.wstring(), "cmrev1:A"));
        CHECK(cmap::armor_skins().empty());
        CHECK(cmap::back_dyes(10084).empty());
        cmap::clear();
    }
    std::filesystem::remove(path);
}

// A build with one section more or less writes the same magic until a release has it: its cache is
// refused too, checksum or not. With no back items the last section is its count alone, a zero.
CM_TEST(content_map, a_cache_with_a_section_more_or_less_is_refused) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{20, 0, armor_pack()}, {22, 0, file_refs_pack()}});
    cmap::set_revision("cmrev1:A");
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_cmap_sections.bin";
    CHECK(cmap::save(path.wstring()));
    const std::string good = read_bytes(path);
    const size_t trailer = std::string("cmrev1:A").size() + 8;
    CHECK(good.size() > trailer + 12);
    if (good.size() <= trailer + 12) return;
    const size_t sum_at = good.size() - trailer - 8;
    CHECK_EQ(good.substr(sum_at - 4, 4), std::string(4, '\0'));
    const auto loads = [&](std::string b, size_t at) {
        const uint64_t sum = cache_sum(b, at);
        std::memcpy(b.data() + at, &sum, 8);
        write_bytes(path, b);
        cmap::clear();
        return cmap::load(path.wstring(), "cmrev1:A");
    };
    CHECK(loads(good, sum_at));
    std::string more = good, less = good;
    more.insert(sum_at, 4, '\0');
    less.erase(sum_at - 4, 4);
    CHECK_FALSE(loads(more, sum_at + 4));
    CHECK_FALSE(loads(less, sum_at - 4));
    CHECK(cmap::armor_skins().empty());
    cmap::clear();
    std::filesystem::remove(path);
}

// Review 2026-12-22: an array count in a content pack is checked against the bytes left
// before memory is reserved for it.
CM_TEST(content_map, a_pack_array_count_larger_than_the_pack_is_cut_to_what_fits) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    PackBuilder b;  // skin_pack(13497, 6506, 1), with counts no pack could hold
    size_t ieTable = kArrDescEnd;
    b.put_u32(ieTable, CONTENT_TYPE_SKINS);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);
    size_t fiTable = ieTable + 16;
    b.put_u32(fiTable, 48);
    b.set_dynarray(6, 1, fiTable);
    size_t cOff = 300;
    b.put_u32(cOff + 16, CONTENT_TYPE_SKINS);
    b.put_u32(cOff + 20, 13497);
    b.put_u32(cOff + 40, 6506);
    b.put_u32(cOff + 48, 1);
    b.ensure(cOff + 128);
    b.set_dynarray(10, 128, cOff);
    b.set_dynarray(4, 0x7FFFFFFFu, fiTable + 4);  // localOffsets
    b.set_dynarray(5, 0xFFFFFFF0u, fiTable + 4);  // externalOffsets
    b.set_dynarray(7, 0x7FFFFFFFu, fiTable + 4);  // stringIndices
    cmap::build_from_packs({{50, 901, b.d}, {30, 900, file_refs_pack()}});
    CHECK_EQ(cmap::resolve(cmap::CONTENT_TYPE_SKIN, 6506), 777u);  // read without asking for gigabytes
    cmap::clear();
}

// Review 2026-12-21: boxes were cut at 64 skins (item 95080 grants 108) and the cache kept
// the count in one byte.
CM_TEST(content_map, a_box_of_more_than_64_skins_keeps_them_all) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    constexpr uint32_t kSkins = 108;
    LocalGraph g;
    g.objs.push_back({CONTENT_TYPE_ITEMS, 95080});
    for (uint32_t c = 0; c < 4; ++c) {  // four contents lists of 27 items
        g.objs.push_back({cmap::CONTENT_TYPE_CONTAINER, 0});
        g.links.push_back({0, 200 + 8 * c, 1 + c});
    }
    for (uint32_t i = 0; i < kSkins; ++i) {
        const size_t item = g.objs.size();
        g.objs.push_back({CONTENT_TYPE_ITEMS, 1000 + i});
        g.objs.push_back({CONTENT_TYPE_SKINS, 5000 + i});
        g.links.push_back({1 + i / 27, 64 + 8 * (i % 27), item});
        g.links.push_back({item, 176, item + 1});
    }
    // An outfit points at two of the skins: they are its own pieces.
    const size_t outfit = g.objs.size();
    g.objs.push_back({cmap::CONTENT_TYPE_OUTFIT, 20});
    g.links.push_back({outfit, 96, 6});   // skin 5000
    g.links.push_back({outfit, 104, 8});  // skin 5001
    std::sort(g.links.begin(), g.links.end(), [](const LocalGraph::Link& a, const LocalGraph::Link& b) {
        return a.from * 288 + a.field < b.from * 288 + b.field;
    });
    cmap::build_from_packs({{5, 0, g.build()}, {10, 0, file_refs_pack()}});
    auto check = [&] {
        const auto& links = cmap::item_links(95080);
        CHECK_EQ(links.size(), size_t{kSkins});
        if (links.size() == kSkins) {
            CHECK_EQ(links[0].id, 5000u);
            CHECK_EQ(links[0].via_item, 1000u);
            CHECK_EQ(links[kSkins - 1].id, 5000u + kSkins - 1);
            CHECK_EQ(links[kSkins - 1].via_item, 1000u + kSkins - 1);
        }
        CHECK(cmap::outfit_skins() == (std::vector<uint32_t>{5000, 5001}));
    };
    check();
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_cmap_bigbox.bin";
    CHECK(cmap::save(path.wstring()));
    cmap::clear();
    CHECK(cmap::outfit_skins().empty());
    CHECK(cmap::load(path.wstring()));
    check();
    cmap::clear();
    std::filesystem::remove(path);
}

CM_TEST(content_map, a_file_lists_the_content_objects_that_use_it) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{7, 902, item_pack(76158, 1, 0)},
                            {50, 901, skin_pack(13497, 6506, 1)},
                            {30, 900, file_refs_pack()}});

    const auto& skin_users = cmap::users_of(777);
    CHECK_EQ(skin_users.size(), size_t{1});
    if (!skin_users.empty()) {
        CHECK_EQ(skin_users[0].type, cmap::CONTENT_TYPE_SKIN);
        CHECK_EQ(skin_users[0].id, 6506u);
    }
    const auto& item_users = cmap::users_of(500);
    CHECK_EQ(item_users.size(), size_t{1});
    if (!item_users.empty()) CHECK_EQ(item_users[0].id, 76158u);
    CHECK(cmap::users_of(12345).empty());

    const auto& granted = cmap::granted_by(cmap::CONTENT_TYPE_SKIN, 6506);
    CHECK_EQ(granted.size(), size_t{1});
    if (!granted.empty()) {
        CHECK_EQ(granted[0].type, cmap::CONTENT_TYPE_ITEM);
        CHECK_EQ(granted[0].id, 76158u);
    }

    // The reverse lookups come back after a cache round trip, and a clear() forgets them.
    std::wstring path = (std::filesystem::temp_directory_path() / "cm_test_cmap_users.bin").wstring();
    CHECK(cmap::save(path));
    cmap::clear();
    CHECK(cmap::users_of(777).empty());
    CHECK(cmap::load(path));
    CHECK_EQ(cmap::users_of(777).size(), size_t{1});
    CHECK_EQ(cmap::granted_by(cmap::CONTENT_TYPE_SKIN, 6506).size(), size_t{1});
    cmap::clear();
    std::filesystem::remove(path);
}

CM_TEST(content_map, objects_lists_every_loaded_object) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{7, 902, item_pack(76158, 1, 0)},
                            {50, 901, skin_pack(13497, 6506, 1)},
                            {30, 900, file_refs_pack()}});
    std::vector<cmap::ContentRef> all = cmap::objects();
    CHECK_EQ(all.size(), size_t{2});
    bool item = false, skin = false;
    for (const auto& r : all) {
        item |= r.type == cmap::CONTENT_TYPE_ITEM && r.id == 76158;
        skin |= r.type == cmap::CONTENT_TYPE_SKIN && r.id == 6506;
    }
    CHECK(item);
    CHECK(skin);
    cmap::clear();
    CHECK(cmap::objects().empty());
}

CM_TEST(content_map, content_kinds_name_their_api_endpoint_and_chat_link) {
    namespace cmap = castlemist::cmap;
    const cmap::ContentKind* item = cmap::content_kind(cmap::CONTENT_TYPE_ITEM);
    CHECK(item != nullptr);
    if (item) {
        CHECK_EQ(std::string(item->api), std::string("items"));
        CHECK_EQ(item->chat_header, uint8_t{0x02});
    }
    const cmap::ContentKind* mount = cmap::content_kind(cmap::CONTENT_TYPE_MOUNT_SKIN);
    CHECK(mount != nullptr);
    if (mount) CHECK_EQ(mount->chat_header, uint8_t{0});  // mount skins have no chat link
    CHECK_EQ(std::string(cmap::content_kind(10)->api), std::string("pets"));
    CHECK_EQ(std::string(cmap::content_kind(48)->api), std::string("minis"));
    CHECK_EQ(std::string(cmap::content_kind(55)->api), std::string("finishers"));
    CHECK_EQ(std::string(cmap::content_kind(23)->api), std::string("gliders"));
    CHECK_EQ(std::string(cmap::content_kind(410)->api), std::string("novelties"));
    CHECK(cmap::content_kind(123456) == nullptr);
}

namespace {

// A colour object (type 9) at content offset `o` of a pack: dataId, one material
// shift stored the game's way (floats x128, brightness +128) inline at +80.
void put_color(PackBuilder& b, size_t c_off, uint32_t o, uint32_t data_id, float brightness, float hue) {
    auto put_f = [&](size_t pos, float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        b.put_u32(pos, u);
    };
    b.put_u32(c_off + o + 16, castlemist::cmap::CONTENT_TYPE_COLOR);
    b.put_u32(c_off + o + 40, data_id);
    b.put_i64(c_off + o + 48, o + 80);  // absolute content offset of the material array
    b.put_u32(c_off + o + 56, 1);
    put_f(c_off + o + 80, brightness + 128);
    put_f(c_off + o + 84, 1.5f * 128);
    put_f(c_off + o + 88, hue);
    put_f(c_off + o + 92, 0.25f * 128);
    put_f(c_off + o + 96, 2.0f * 128);
}

} // namespace

CM_TEST(content_map, palettes_resolve_local_and_external_colours) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    // Pack 902: palette (uid 70, base RGB 128,26,26) at 0 listing its own colour
    // at 288 and an external one at offset 0 of file index 1 (fileId 901).
    PackBuilder p;
    size_t ie = kArrDescEnd;
    p.put_u32(ie, cmap::CONTENT_TYPE_PALETTE);
    p.put_u32(ie + 16, cmap::CONTENT_TYPE_COLOR);
    p.put_u32(ie + 20, 288);
    p.set_dynarray(3, 2, ie);
    size_t eo = ie + 32;
    p.put_u32(eo, 64 + 24);  // the second entry's pointer is external
    p.put_u32(eo + 4, 1);
    p.set_dynarray(5, 1, eo);
    size_t c = 400;
    p.put_u32(c + 16, cmap::CONTENT_TYPE_PALETTE);
    p.put_u32(c + 20, 70);
    p.put_bytes(c + 40, {26, 26, 128});  // BGR
    p.put_i64(c + 48, 64);
    p.put_u32(c + 56, 2);
    p.put_i64(c + 64, 288);  // local colour
    p.put_i64(c + 88, 0);    // external colour's offset in its pack
    put_color(p, c, 288, 1234, 7, 100);
    p.ensure(c + 576);
    p.set_dynarray(10, 576, c);

    PackBuilder q;  // fileId 901: the external colour
    q.put_u32(kArrDescEnd, cmap::CONTENT_TYPE_COLOR);
    q.set_dynarray(3, 1, kArrDescEnd);
    put_color(q, 300, 0, 4321, -5, 30);
    q.ensure(300 + 288);
    q.set_dynarray(10, 288, 300);

    cmap::build_from_packs({{3, 902, p.d}, {2, 901, q.d}, {1, 900, file_refs_pack()}});
    const cmap::Palette* pal = cmap::palette(70);
    CHECK(pal != nullptr);
    if (!pal) return;
    CHECK_EQ(pal->base[0], uint8_t{128});
    CHECK_EQ(pal->base[2], uint8_t{26});
    CHECK_EQ(pal->colors.size(), size_t{2});
    CHECK_EQ(pal->colors[0].id, 1234u);
    CHECK_EQ(pal->colors[1].id, 4321u);
    CHECK_NEAR(pal->colors[0].materials[0].brightness, 7.0, 1e-5);
    CHECK_NEAR(pal->colors[0].materials[0].contrast, 1.5, 1e-5);
    CHECK_NEAR(pal->colors[0].materials[0].hue, 100.0, 1e-5);
    CHECK_NEAR(pal->colors[0].materials[0].saturation, 0.25, 1e-5);
    CHECK_NEAR(pal->colors[1].materials[0].brightness, -5.0, 1e-5);

    // Survives the disk cache.
    const auto path = std::filesystem::temp_directory_path() / "cm_test_palette_cache.bin";
    CHECK(cmap::save(path.wstring()));
    cmap::clear();
    CHECK(cmap::palette(70) == nullptr);
    CHECK(cmap::load(path.wstring()));
    pal = cmap::palette(70);
    CHECK(pal != nullptr);
    if (pal) CHECK_NEAR(pal->colors[1].materials[0].hue, 30.0, 1e-5);
    std::filesystem::remove(path);
    cmap::clear();
}

// Review R20 #9: the cache is keyed by the archive revision it was built from, and a
// caller that names a revision gets nothing from a cache of another one (or of none).
CM_TEST(content_map, the_cache_answers_only_for_its_archive_revision) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{20, 0, skin_pack_with_token(517, 1, 0x00000348C28A32A3ull)}, {10, 0, file_refs_pack()}});
    cmap::set_revision("cmrev1:A");
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "cm_test_cmap_revision.bin";
    CHECK(cmap::save(path.wstring()));
    cmap::clear();
    CHECK(cmap::revision().empty());

    CHECK(!cmap::load(path.wstring(), "cmrev1:B"));
    CHECK_EQ(cmap::skin_token(517), 0ull);  // refused before anything was read
    CHECK(cmap::revision().empty());

    CHECK(cmap::load(path.wstring(), "cmrev1:A"));
    CHECK_EQ(cmap::skin_token(517), 0x00000348C28A32A3ull);
    CHECK_EQ(cmap::revision(), std::string("cmrev1:A"));
    cmap::clear();
    CHECK(cmap::load(path.wstring()));  // no revision asked for: any cache, its revision kept
    CHECK_EQ(cmap::revision(), std::string("cmrev1:A"));
    cmap::clear();

    // A cache with its trailer cut off: the checksum covers the revision, so it is refused.
    std::string bytes;
    {
        std::ifstream in(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(bytes.size() > 16);
    if (bytes.size() <= 16) return;
    bytes.resize(bytes.size() - 8 - std::string("cmrev1:A").size());
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    CHECK(!cmap::load(path.wstring(), "cmrev1:A"));
    CHECK(!cmap::load(path.wstring()));
    CHECK(cmap::revision().empty());
    CHECK_EQ(cmap::skin_token(517), 0ull);
    cmap::clear();
    std::filesystem::remove(path);
}

// The code name of an object that uses a file survives the disk cache:
// the Name column's content folder comes from it in a later session.
CM_TEST(content_map, a_files_code_name_survives_the_cache) {
    namespace cmap = castlemist::cmap;
    PackBuilder b;
    const size_t ie = kArrDescEnd, fi = ie + 16, si = fi + 4, strings = si + 8, text = strings + 8, c = 300;
    b.put_u32(ie, CONTENT_TYPE_SKINS);
    b.ensure(ie + 16);
    b.set_dynarray(3, 1, ie);
    b.put_u32(fi, 48);   // the file slot
    b.set_dynarray(6, 1, fi);
    b.put_u32(si, 56);   // the string slot
    b.set_dynarray(7, 1, si);
    b.put_u32(288, 24);  // the name field is a pointer (a local fixup) to that slot
    b.set_dynarray(4, 1, 288);
    b.put_i64(strings, static_cast<int64_t>(text - strings));
    size_t at = text;
    for (const char ch : std::string("vl8Av.4gynM")) b.put_bytes(at, {static_cast<uint8_t>(ch), 0}), at += 2;
    b.put_bytes(at, {0, 0});
    b.set_dynarray(9, 1, strings);
    b.put_u32(c + 16, CONTENT_TYPE_SKINS);
    b.put_u32(c + 40, 517);
    b.put_u32(c + 24, 56); // the name field -> the slot
    b.put_u32(c + 48, 1);  // fileRefs[1] = 777
    b.put_u32(c + 56, 0);  // strings[0]
    b.ensure(c + 128);
    b.set_dynarray(10, 128, c);

    cmap::clear();
    cmap::build_from_packs({{20, 0, b.d}, {10, 0, file_refs_pack()}});
    CHECK_EQ(cmap::name_for_fileid(777), std::string("vl8Av.4gynM"));
    const auto path = std::filesystem::temp_directory_path() / "cm_test_cmap_code_names.bin";
    CHECK(cmap::save(path.wstring()));
    cmap::clear();
    CHECK(cmap::name_for_fileid(777).empty());
    CHECK(cmap::load(path.wstring()));
    CHECK_EQ(cmap::name_for_fileid(777), std::string("vl8Av.4gynM"));
    CHECK(cmap::name_for_fileid(500).empty());

    // A cache cut off inside the section is refused whole.
    std::vector<char> bytes;
    {
        std::ifstream in(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    bytes.resize(bytes.size() - 6);
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    cmap::clear();
    CHECK_FALSE(cmap::load(path.wstring()));
    CHECK(cmap::file_code_names().empty());
    cmap::clear();
    std::filesystem::remove(path);
}

namespace {

std::string code_of(std::u16string_view folder) {
    const std::u16string c = castlemist::cschema::mangle_name(folder);
    return std::string(c.begin(), c.end());
}

// file_refs_pack() (fileRefs[0] = 500, [1] = 777) that is also the root: its namespace table
// is Gw2 > Common > @p folders, each stored as the hash of its name.
std::vector<uint8_t> root_pack(const std::vector<std::u16string>& folders) {
    PackBuilder b;
    b.d = file_refs_pack();
    std::vector<std::pair<std::u16string, uint32_t>> rows{{u"Gw2", UINT32_MAX}, {u"Gw2.Common", 0}};
    for (const auto& f : folders) rows.push_back({f, 1});
    const size_t table = 600, text = table + rows.size() * 16;
    size_t at = text;
    for (size_t i = 0; i < rows.size(); ++i) {
        const size_t p = table + i * 16;
        b.put_i64(p, static_cast<int64_t>(at) - static_cast<int64_t>(p));
        b.put_u32(p + 8, 1);
        b.put_u32(p + 12, rows[i].second);
        for (const char16_t ch : castlemist::cschema::mangle_name(rows[i].first))
            b.put_bytes(at, {static_cast<uint8_t>(ch), 0}), at += 2;
        b.put_bytes(at, {0, 0});
        at += 2;
    }
    b.set_dynarray(1, static_cast<uint32_t>(rows.size()), table);
    return b.d;
}

// One object per code name, dataIds from @p first_id, each listing fileRefs[@p file_ref] twice.
std::vector<uint8_t> named_objects_pack(const std::vector<std::string>& code_names, uint32_t first_id, uint32_t file_ref) {
    PackBuilder b;
    const uint32_t n = static_cast<uint32_t>(code_names.size());
    const size_t ie = kArrDescEnd, fi = ie + n * 16, si = fi + n * 8, strings = si + n * 4 + 4, text = strings + n * 8;
    const size_t c = text + n * 32, lo = c + n * 128;
    b.ensure(lo + n * 4);
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t o = i * 128;
        b.put_u32(ie + i * 16, CONTENT_TYPE_SKINS);
        b.put_u32(ie + i * 16 + 4, o);
        b.put_u32(fi + i * 8, o + 48);
        b.put_u32(fi + i * 8 + 4, o + 52);
        b.put_u32(si + i * 4, o + 56);
        b.put_i64(strings + i * 8, static_cast<int64_t>(text + i * 32) - static_cast<int64_t>(strings + i * 8));
        size_t at = text + i * 32;
        for (const char ch : code_names[i]) b.put_bytes(at, {static_cast<uint8_t>(ch), 0}), at += 2;
        b.put_u32(lo + i * 4, o + 24);  // the name field: a pointer to the string slot
        b.put_u32(c + o + 24, o + 56);
        b.put_u32(c + o + 16, CONTENT_TYPE_SKINS);
        b.put_u32(c + o + 40, first_id + i);
        b.put_u32(c + o + 48, file_ref);
        b.put_u32(c + o + 52, file_ref);
        b.put_u32(c + o + 56, i);
    }
    b.set_dynarray(3, n, ie);
    b.set_dynarray(4, n, lo);
    b.set_dynarray(6, n * 2, fi);
    b.set_dynarray(7, n, si);
    b.set_dynarray(9, n, strings);
    b.set_dynarray(10, n * 128, c);
    return b.d;
}

} // namespace

// A file several objects use keeps the code name of the folder most of them are in
// (not the last one read), a folder the shipped table names before any other.
CM_TEST(content_map, a_shared_file_is_named_by_its_most_used_folder) {
    namespace cmap = castlemist::cmap;
    const std::u16string achievement = u"Gw2.Common.Achievement", skin = u"Gw2.Common.Skin";  // both in the table
    const std::string a = code_of(achievement), s = code_of(skin);
    const std::string lo = std::min(a, s), hi = std::max(a, s);
    const uint32_t root = castlemist::cschema::CONTENT_ROOT_FILE_ID;
    const auto name_after = [&](const std::vector<std::vector<uint8_t>>& packs) {
        cmap::clear();
        std::vector<cmap::PackBytes> in{{1, root, root_pack({achievement, skin})}};
        for (const auto& p : packs) in.push_back({static_cast<uint32_t>(in.size() + 1), 0, p});
        cmap::build_from_packs(in);
        std::string first = cmap::name_for_fileid(777);
        // The same packs the other way round name the file the same way.
        std::reverse(in.begin(), in.end());
        cmap::clear();
        cmap::build_from_packs(in);
        CHECK_EQ(cmap::name_for_fileid(777), first);
        CHECK(cmap::name_for_fileid(500).empty());
        cmap::clear();
        return first;
    };
    // The folder with the most users, whichever is read last; one of its objects, the lowest.
    CHECK_EQ(name_after({named_objects_pack({hi + ".bbbbb", hi + ".aaaaa"}, 1, 1), named_objects_pack({lo + ".aaaaa"}, 9, 1)}),
             hi + ".aaaaa");
    // A tie: the lowest folder code.
    CHECK_EQ(name_after({named_objects_pack({hi + ".aaaaa"}, 1, 1), named_objects_pack({lo + ".zzzzz"}, 9, 1)}), lo + ".zzzzz");
    // A folder with a known name beats an unknown one with more users.
    CHECK_EQ(name_after({named_objects_pack({"00000.aaaaa", "00000.bbbbb", "00000.ccccc", hi + ".aaaaa"}, 1, 1)}), hi + ".aaaaa");
    // Only unknown folders: the most used of them.
    CHECK_EQ(name_after({named_objects_pack({"00000.aaaaa", "11111.bbbbb", "11111.ccccc"}, 1, 1)}), std::string("11111.bbbbb"));
    // An object that lists the file twice is one user (two objects beat it).
    CHECK_EQ(name_after({named_objects_pack({lo + ".aaaaa"}, 1, 1), named_objects_pack({hi + ".aaaaa", hi + ".bbbbb"}, 5, 1)}),
             hi + ".aaaaa");
}
