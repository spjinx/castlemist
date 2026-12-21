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

#include "test_framework.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_names.h"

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
    const auto result = verify_namespace_names(rows, u"Gw2", words);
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

    const auto limited = verify_namespace_names(rows, u"Gw2", words, 1);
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
    const auto result = verify_namespace_names(rows, u"Gw2", words);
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

CM_TEST(content_schema, resolves_an_item_to_its_skin_across_a_shared_anchor_pack) {
    PackBuilder b;

    // fileRefs: non-empty just so this pack qualifies as its own "anchor"
    // (resolve_item_skin's pack-search accepts the first pack it finds with
    // a non-empty file_refs table).
    size_t frPtrs = kArrDescEnd;
    size_t frPairs = frPtrs + 8;
    b.put_i64(frPtrs, static_cast<int64_t>(frPairs) - static_cast<int64_t>(frPtrs));
    b.put_bytes(frPairs, {0xF3, 0x02, 0x00, 0x01});  // fileId 500, unused by this test
    b.set_dynarray(2, 1, frPtrs);

    // indexEntries: two objects -- item @ content-relative 0, skin @ 288.
    size_t ieTable = frPairs + 4;
    b.ensure(ieTable + 32);
    b.put_u32(ieTable, CONTENT_TYPE_ITEMS);          // entry[0].type
    b.put_u32(ieTable + 16, CONTENT_TYPE_SKINS);     // entry[1].type
    b.put_u32(ieTable + 16 + 4, 288);                // entry[1].offset
    b.set_dynarray(3, 2, ieTable);

    // externalOffsets: one fixup inside the item object, at +176 (exactly
    // ITEM_SKIN_FIXUP_HINT, so it's the closest -- and only -- candidate),
    // pointing at file index 0 (this same pack, since target_base_id =
    // anchor_base_id + target_file_index).
    size_t eoTable = ieTable + 32;
    b.ensure(eoTable + 8);
    b.put_u32(eoTable + 0, 176);  // reloc_offset
    b.put_u32(eoTable + 4, 0);    // target_file_index
    b.set_dynarray(5, 1, eoTable);

    // content: item [0,288) references skin-object-offset 288 at its own
    // +176; skin [288,336) carries unique_id 9999 at its own +20.
    size_t cOff = 300;
    uint32_t cLen = 336;
    b.put_u32(cOff + 176, 288);  // the raw offset the skin fixup points at
    b.put_u32(cOff + 288 + 20, 9999);  // skin's unique_id
    b.ensure(cOff + cLen);
    b.set_dynarray(10, cLen, cOff);

    auto pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    std::vector<ContentObject> items = get_objects_of_type(*pack, CONTENT_TYPE_ITEMS);
    CHECK_EQ(items.size(), size_t{1});

    const uint32_t kItemBaseId = 5000;
    std::vector<uint8_t> saved = b.d;  // load_pack_bytes hands back the same bytes for its own baseId
    auto load = [&](uint32_t base_id) -> std::optional<std::vector<uint8_t>> {
        return base_id == kItemBaseId ? std::optional<std::vector<uint8_t>>(saved) : std::nullopt;
    };

    std::optional<SkinResolution> skin = resolve_item_skin(kItemBaseId, *pack, items[0], load);
    CHECK(skin.has_value());
    CHECK_EQ(skin->skin_base_id, kItemBaseId);
    CHECK_EQ(skin->skin_id, 9999u);
}

CM_TEST(content_schema, item_with_no_external_offsets_resolves_no_skin) {
    PackBuilder b;
    size_t cOff = 300;
    b.ensure(cOff + 288);
    size_t ieTable = kArrDescEnd;
    b.put_u32(ieTable, CONTENT_TYPE_ITEMS);
    b.ensure(ieTable + 16);
    b.set_dynarray(3, 1, ieTable);
    b.set_dynarray(10, 288, cOff);

    auto pack = parse_content_pack(b.d);
    CHECK(pack.has_value());
    auto load = [](uint32_t) -> std::optional<std::vector<uint8_t>> { return std::nullopt; };
    std::optional<SkinResolution> skin =
        resolve_item_skin(5000, *pack, get_objects_of_type(*pack, CONTENT_TYPE_ITEMS)[0], load);
    CHECK_FALSE(skin.has_value());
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
    // Same payload layout, but a pre-fix cache can have an empty token table.
    {
        std::fstream old(std::filesystem::path(path), std::ios::binary | std::ios::in | std::ios::out);
        CHECK(old.write("GC9N", 4).good());
    }
    CHECK_FALSE(cmap::load(path));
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

    // A cache written before revisions were recorded: no trailer.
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
    CHECK(cmap::load(path.wstring()));
    CHECK(cmap::revision().empty());
    CHECK_EQ(cmap::skin_token(517), 0x00000348C28A32A3ull);
    cmap::clear();
    std::filesystem::remove(path);
}
