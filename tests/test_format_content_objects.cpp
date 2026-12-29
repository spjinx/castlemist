/// @file
/// @brief Tests for content objects (content_objects.h): the stored name code, the shipped
/// name table and the one lookup that labels an object. Synthetic bytes only.

#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_objects.h"

#include <cstring>
#include <string>
#include <vector>

using namespace castlemist::cschema;

namespace {

// Gw2 > Common > {Region, (a folder with no proven name)}.
std::vector<ContentNamespace> small_tree() {
    return {
        {mangle_name(u"Gw2"), 1, std::nullopt},
        {mangle_name(u"Gw2.Common"), 2, 0},
        {mangle_name(u"Gw2.Common.Region"), 2, 1},
        {u"Zz9+/", 2, 1},
    };
}

std::string code_of(std::u16string_view name) {
    const auto code = mangle_name(name);
    return {code.begin(), code.end()};
}

constexpr char kNamespaceTable[] = "Gw2\nGw2.Common\nGw2.Common.Region\n";

/// One synthetic cntc pack: "Main" at 12, the PackContent struct at 28, then the index
/// (array 3), the string fixups (7), the strings (9) and the content (10).
struct Pack {
    std::vector<uint8_t> d = std::vector<uint8_t>(28 + 4 + 11 * 12, 0);
    Pack() {
        std::memcpy(d.data(), "PF", 2);
        d[6] = 12;
        std::memcpy(d.data() + 8, "cntc", 4);
        std::memcpy(d.data() + 12, "Main", 4);
    }
    void put32(size_t at, uint32_t v) { std::memcpy(d.data() + at, &v, 4); }
    void put64(size_t at, uint64_t v) { std::memcpy(d.data() + at, &v, 8); }
    /// Append @p bytes as array @p index with @p count records; returns where they start.
    size_t add_array(int index, uint32_t count, const std::vector<uint8_t>& bytes) {
        const size_t field = 28 + 4 + static_cast<size_t>(index) * 12;
        const size_t at = d.size();
        d.insert(d.end(), bytes.begin(), bytes.end());
        put32(field, count);
        put64(field + 4, at - (field + 4));
        return at;
    }
};

std::vector<uint8_t> words(std::initializer_list<uint32_t> values) {
    std::vector<uint8_t> out(values.size() * 4);
    size_t i = 0;
    for (const uint32_t v : values) std::memcpy(out.data() + 4 * i++, &v, 4);
    return out;
}

/// Two typed objects. Object A (type 0, 32 bytes at 0) keeps its name slot at 72: inside
/// object B's byte range, as nested objects do in the game. Object B (type 1, at 32) has
/// no name field. Object C (type 0, at 80) has a null name. B and C are parts of A (their
/// root row is 0). A's name field is a pointer, so a local fixup (array 4) marks it.
Pack three_objects(const std::vector<ContentNamespace>& rows, std::u16string_view stored) {
    Pack p;
    p.add_array(3, 3, words({0, 0, 2, 0xFFFFFFFF, 1, 32, 2, 0, 0, 80, 3, 0}));
    p.add_array(4, 1, words({24}));
    p.add_array(7, 1, words({72}));
    // One string: an 8-byte self-relative pointer, then the UTF-16 text.
    std::vector<uint8_t> strings(8 + (stored.size() + 1) * 2, 0);
    const uint64_t rel = 8;
    std::memcpy(strings.data(), &rel, 8);
    std::memcpy(strings.data() + 8, stored.data(), stored.size() * 2);
    p.add_array(9, 1, strings);
    std::vector<uint8_t> content(112, 0);
    const auto put = [&content](size_t at, uint64_t v, size_t size) { std::memcpy(content.data() + at, &v, size); };
    put(20, 501, 4);  // A: uid
    put(24, 72, 8);   // A: name field -> the slot at 72
    put(40, 9001, 4); // A: data id
    put(72, 0, 4);    // the slot: string index 0
    put(80 + 20, 502, 4);
    put(80 + 24, 0, 8);  // C: null name
    p.add_array(10, static_cast<uint32_t>(content.size()), content);
    (void)rows;
    return p;
}

const std::vector<ContentTypeInfo> kTypes = {
    {0u, 20u, 40u, 24u, false},                                   // uid, data id and a name
    {0u, std::nullopt, std::nullopt, std::nullopt, false},        // none of them
};

} // namespace

// The object rule: the stored code is the hash of the bare name, with no folder in front.
// These codes are what the archive stores for these objects (docs/research/gw2-content-objects.md).
CM_TEST(content_objects, an_object_code_is_the_hash_of_its_bare_name) {
    CHECK(mangle_name(u"Halloween") == u"dO9Px");          // a region object in Gw2.Common.Region
    CHECK(mangle_name(u"Master Crafter") == u"HErqQ");     // title 11 of the public API
    CHECK(mangle_name(u"Mini Chickenado") == u"iI4XA");    // mini 293 of the public API
    CHECK(mangle_name(u"NavigationLinkDef") == u"KshV0");
    CHECK(mangle_name(u"NavigationLinkDef 02") == u"Hz1pR");
    CHECK(mangle_name(u"NavigationNodeDef 117") == u"6eJ5Z");
    // The folder is not part of what is hashed.
    CHECK(mangle_name(u"Gw2.Common.Region.Halloween") != u"dO9Px");
    CHECK(mangle_name(u"Gw2.Common.Region") == u"gFof3");
}

CM_TEST(content_objects, the_table_keys_a_name_by_folder_code_and_its_own_hash) {
    const ContentObjectNames names("@gFof3\nHalloween\nJade Sea\r\n\n@Zz9+/\nCave \t2\t1-3,12\nCave\n");
    CHECK_FALSE(names.refused());
    CHECK_EQ(names.size(), 7u);
    CHECK(names.find(u"gFof3", "dO9Px") == "Halloween");
    CHECK(names.find(u"gFof3", code_of(u"Jade Sea")) == "Jade Sea");
    CHECK(names.find(u"Zz9+/", code_of(u"Cave 01")) == "Cave 01");  // padded to the run's width
    CHECK(names.find(u"Zz9+/", code_of(u"Cave 03")) == "Cave 03");
    CHECK(names.find(u"Zz9+/", code_of(u"Cave 12")) == "Cave 12");
    CHECK(names.find(u"Zz9+/", code_of(u"Cave")) == "Cave");
    // Not in the run, another folder, a near miss, and codes that are not codes.
    CHECK(names.find(u"Zz9+/", code_of(u"Cave 04")).empty());
    CHECK(names.find(u"Zz9+/", code_of(u"Cave 1")).empty());
    CHECK(names.find(u"Zz9+/", "dO9Px").empty());
    CHECK(names.find(u"gFof3", code_of(u"halloween")).empty());
    CHECK(names.find(u"gFof", "dO9Px").empty());
    CHECK(names.find(u"gFof3", "dO9P.").empty());
    CHECK(names.find(u"gFof3", "").empty());
}

CM_TEST(content_objects, a_malformed_table_is_refused_whole) {
    CHECK_FALSE(ContentObjectNames("").refused());
    CHECK_EQ(ContentObjectNames("").size(), 0u);
    CHECK_FALSE(ContentObjectNames("@gFof3\n").refused());
    CHECK_FALSE(ContentObjectNames("@gFof3\n" + std::string(96, 'a')).refused());
    for (const std::string bad : {
             std::string("Halloween\n"),                    // a name before any folder
             std::string("@gFof\nHalloween\n"),             // a code of four characters
             std::string("@gFo.3\nHalloween\n"),            // not base64
             std::string("@gFof3\n Halloween\n"),           // padded
             std::string("@gFof3\nHalloween \n"),
             std::string("@gFof3\nCaf\xC3\xA9\n"),          // not ASCII
             std::string("@gFof3\n") + std::string(97, 'a'),
             std::string("@gFof3\nCave \t2\n"),             // a run with no ranges
             std::string("@gFof3\nCave \t2\t\n"),
             std::string("@gFof3\nCave \t0\t1-3\n"),        // width 0
             std::string("@gFof3\nCave \tx\t1-3\n"),
             std::string("@gFof3\nCave \t2\t3-1\n"),        // backwards
             std::string("@gFof3\nCave \t2\t1-\n"),
             std::string("@gFof3\nCave \t2\t1,,2\n"),
             std::string("@gFof3\n\t2\t1-3\n"),             // no base
             std::string("@gFof3\nCave \t2\t1-200000\n"),   // over 100,000 numbers
             std::string("@gFof3\nHalloween\n@gFof3\nCave \t2\t1-x\n")}) {
        const ContentObjectNames names(bad);
        CHECK(names.refused());
        CHECK_EQ(names.size(), 0u);
        CHECK(names.find(u"gFof3", "dO9Px").empty());  // nothing of a refused table is used
    }
}

CM_TEST(content_objects, the_shipped_table_parses) {
    const ContentObjectNames names;
    CHECK_FALSE(names.refused());
    CHECK(names.size() > 41000);
    CHECK(names.find(u"gFof3", "dO9Px") == "Halloween");
}

CM_TEST(content_objects, the_lookup_gives_type_folder_name_and_whether_it_is_proven) {
    const auto rows = small_tree();
    const ContentObjectIndex index(rows, "@gFof3\nHalloween\n@Zz9+/\nCave\n", kNamespaceTable);
    CHECK_EQ(index.proven_folders(), 3u);
    CHECK(index.folder(0) == "Gw2");
    CHECK(index.folder(2) == "Gw2.Common.Region");
    CHECK(index.folder(3) == "Gw2.Common.~Zz9+/");
    CHECK(index.folder(4).empty());
    CHECK(index.folder_proven(2));
    CHECK_FALSE(index.folder_proven(3));
    CHECK_FALSE(index.folder_proven(4));

    ContentObjectRow object;
    object.type = 60;
    object.namespace_index = 2;
    object.uid = 34;
    object.name_code = "dO9Px";
    auto label = index.label(object);
    CHECK_EQ(label.type, 60u);
    CHECK(label.folder == "Gw2.Common.Region");
    CHECK(label.folder_proven);
    CHECK(label.name == "Halloween");
    CHECK(label.name_proven);

    // A proven name in a folder that is not proven itself.
    object.namespace_index = 3;
    object.name_code = code_of(u"Cave");
    label = index.label(object);
    CHECK(label.folder == "Gw2.Common.~Zz9+/");
    CHECK_FALSE(label.folder_proven);
    CHECK(label.name == "Cave");
    CHECK(label.name_proven);

    // The right name in the wrong folder proves nothing there.
    object.name_code = "dO9Px";
    label = index.label(object);
    CHECK(label.name == "~dO9Px");
    CHECK_FALSE(label.name_proven);
}

CM_TEST(content_objects, an_unknown_name_falls_back_to_the_code_then_the_uid) {
    const auto rows = small_tree();
    const ContentObjectIndex index(rows, "@gFof3\nHalloween\n", kNamespaceTable);
    ContentObjectRow object;
    object.namespace_index = 2;
    object.uid = 77;
    object.name_code = "AbCdE";
    CHECK(index.label(object).name == "~AbCdE");
    CHECK_FALSE(index.label(object).name_proven);
    object.name_code.clear();
    CHECK(index.label(object).name == "#77");
    CHECK_FALSE(index.label(object).name_proven);
    object.uid.reset();
    CHECK(index.label(object).name.empty());
    object.namespace_index = 99;  // outside the table
    object.name_code = "dO9Px";
    CHECK(index.label(object).name == "~dO9Px");
    CHECK(index.label(object).folder.empty());
    CHECK_FALSE(index.label(object).folder_proven);

    // A refused object table names nothing; the folders are still there.
    const ContentObjectIndex refused(rows, "Halloween\n", kNamespaceTable);
    CHECK(refused.names().refused());
    object.namespace_index = 2;
    CHECK(refused.label(object).name == "~dO9Px");
    CHECK(refused.label(object).folder == "Gw2.Common.Region");
}

CM_TEST(content_objects, folder_paths_survive_parents_listed_late_and_loops) {
    const std::vector<ContentNamespace> rows{
        {mangle_name(u"Gw2.Common"), 2, 1},  // its parent comes after it
        {mangle_name(u"Gw2"), 1, std::nullopt},
        {u"AAAAA", 2, 3},                    // 2 and 3 point at each other
        {u"BBBBB", 2, 2},
        {u"CCCCC", 2, 4},                    // its own parent
        {u"DDDDD", 2, 999},                  // a parent outside the table
    };
    const ContentObjectIndex index(rows, "", "Gw2\nGw2.Common\n");
    CHECK(index.folder(0) == "Gw2.Common");
    CHECK(index.folder(1) == "Gw2");
    CHECK(index.folder(2) == "~BBBBB.~AAAAA");
    CHECK(index.folder(3) == "~BBBBB");
    CHECK(index.folder(4) == "~CCCCC");
    CHECK(index.folder(5) == "~DDDDD");
    CHECK_EQ(index.proven_folders(), 2u);
}

CM_TEST(content_objects, reads_the_name_through_the_type_tables_name_field) {
    const auto rows = small_tree();
    const std::u16string stored = u"gFof3.dO9Px";
    const Pack pack = three_objects(rows, stored);
    const auto objects = read_content_objects(pack.d, kTypes, rows);
    CHECK(objects.has_value());
    if (!objects) return;
    CHECK_EQ(objects->size(), 3u);
    // A: the slot lies in B's bytes, and the name is still A's.
    CHECK_EQ((*objects)[0].type, 0u);
    CHECK_EQ((*objects)[0].namespace_index, 2u);
    CHECK_EQ((*objects)[0].offset, 0u);
    CHECK((*objects)[0].uid == 501u);
    CHECK((*objects)[0].data_id == 9001u);
    CHECK((*objects)[0].name_code == "dO9Px");
    // B: its type has no name, uid or data id field.
    CHECK_EQ((*objects)[1].type, 1u);
    CHECK((*objects)[1].name_code.empty());
    CHECK_FALSE((*objects)[1].uid.has_value());
    CHECK_FALSE((*objects)[1].data_id.has_value());
    // C: a null name.
    CHECK((*objects)[2].uid == 502u);
    CHECK((*objects)[2].name_code.empty());

    const ContentObjectIndex index(rows, "@gFof3\nHalloween\n", kNamespaceTable);
    CHECK(index.label((*objects)[0]).name == "Halloween");
    CHECK(index.label((*objects)[0]).name_proven);
    CHECK(index.label((*objects)[2]).name == "#502");
}

CM_TEST(content_objects, a_name_outside_the_objects_own_folder_or_shape_is_left_empty) {
    const auto rows = small_tree();
    for (const std::u16string_view stored : {u"1q3GI.dO9Px",   // another folder's code
                                             u"gFof3.dO9P",    // too short
                                             u"gFof3.dO9Pxx",  // too long
                                             u"gFof3-dO9Px",   // no dot
                                             u"gFof3.dO9P ",   // not base64
                                             u"Halloween"}) {
        const Pack pack = three_objects(rows, stored);
        const auto objects = read_content_objects(pack.d, kTypes, rows);
        CHECK(objects.has_value());
        if (objects) CHECK((*objects)[0].name_code.empty());
    }
    // Without the type table no field is read, and the rows are still listed.
    const Pack pack = three_objects(rows, u"gFof3.dO9Px");
    const auto untyped = read_content_objects(pack.d, {}, rows);
    CHECK(untyped.has_value());
    if (untyped) {
        CHECK_EQ(untyped->size(), 3u);
        CHECK((*untyped)[0].name_code.empty());
        CHECK_FALSE((*untyped)[0].uid.has_value());
    }
}

CM_TEST(content_objects, damaged_packs_are_refused_or_read_without_names) {
    const auto rows = small_tree();
    const Pack good = three_objects(rows, u"gFof3.dO9Px");
    CHECK_FALSE(read_content_objects({}, kTypes, rows).has_value());
    auto not_cntc = good.d;
    not_cntc[8] = 'x';
    CHECK_FALSE(read_content_objects(not_cntc, kTypes, rows).has_value());
    // Every truncation either fails cleanly or reads rows; none may read out of bounds.
    for (size_t size = 0; size < good.d.size(); size += 3) {
        const auto cut = read_content_objects(std::span(good.d.data(), size), kTypes, rows);
        if (cut) CHECK(cut->size() <= 3);
    }
    // An index count the chunk cannot hold.
    auto huge = good;
    huge.put32(28 + 4 + 3 * 12, 0x7FFFFFFF);
    CHECK_FALSE(read_content_objects(huge.d, kTypes, rows).has_value());
    // A name field that points outside the content, and an object offset outside it.
    auto wild = good;
    const size_t content_at = wild.d.size() - 112;
    wild.put64(content_at + 24, 0xFFFFFFFFFFFFull);
    wild.put32(28 + 4 + 11 * 12 + 4, 0xFFFFFF00);  // object A's offset in the index
    const auto read = read_content_objects(wild.d, kTypes, rows);
    CHECK(read.has_value());
    if (read) {
        CHECK((*read)[0].name_code.empty());
        CHECK_FALSE((*read)[0].uid.has_value());
    }
}

// ---- One reader for every user of a code name ----

CM_TEST(content_objects, an_object_without_a_name_takes_the_name_of_the_object_it_is_part_of) {
    const auto rows = small_tree();
    const Pack pack = three_objects(rows, u"gFof3.dO9Px");
    const auto objects = read_content_objects(pack.d, kTypes, rows);
    CHECK(objects.has_value());
    if (!objects) return;
    CHECK_FALSE((*objects)[0].root_index.has_value());
    CHECK((*objects)[1].root_index == 0u);
    CHECK((*objects)[0].folder_code == "gFof3");
    CHECK((*objects)[1].folder_code.empty());

    // A: its own name, though the slot lies in B's bytes.
    const auto a = content_code_name(*objects, 0);
    CHECK(a.text == "gFof3.dO9Px");
    CHECK_FALSE(a.from_root);
    // B (a type without a name field) and C (a null name): the name of A, marked as such.
    for (const size_t part : {size_t{1}, size_t{2}}) {
        const auto name = content_code_name(*objects, part);
        CHECK(name.text == "gFof3.dO9Px");
        CHECK(name.from_root);
    }
    CHECK(content_code_name(*objects, 3).text.empty());  // no such row

    // A root row that is out of range, or the object itself, gives no name and no loop.
    auto damaged = *objects;
    damaged[1].root_index = 99;
    damaged[2].root_index = 2;
    CHECK(content_code_name(damaged, 1).text.empty());
    CHECK(content_code_name(damaged, 2).text.empty());
    // A part of a part without a name: one step only.
    damaged[2].root_index = 1;
    CHECK(content_code_name(damaged, 2).text.empty());
}

CM_TEST(content_objects, the_untyped_read_finds_the_same_names_without_the_root_tables) {
    const auto rows = small_tree();
    const Pack pack = three_objects(rows, u"gFof3.dO9Px");
    const auto typed = read_content_objects(pack.d, kTypes, rows);
    const auto untyped = read_content_objects_untyped(pack.d);
    CHECK(typed.has_value());
    CHECK(untyped.has_value());
    if (!typed || !untyped) return;
    CHECK_EQ(untyped->size(), 3u);
    for (size_t i = 0; i < 3; ++i) {
        CHECK((*untyped)[i].name_code == (*typed)[i].name_code);
        CHECK(content_code_name(*untyped, i).text == content_code_name(*typed, i).text);
        CHECK_FALSE((*untyped)[i].uid.has_value());
    }
    // The folder half is not checked without the namespace table.
    const auto other = read_content_objects_untyped(three_objects(rows, u"1q3GI.dO9Px").d);
    CHECK(other.has_value());
    if (other) CHECK(content_code_name(*other, 0).text == "1q3GI.dO9Px");

    // Without a local fixup on the field, its bytes are not a pointer: no name.
    Pack plain = pack;
    plain.put32(28 + 4 + 4 * 12, 0);
    const auto none = read_content_objects_untyped(plain.d);
    CHECK(none.has_value());
    if (none) CHECK((*none)[0].name_code.empty());
}

CM_TEST(content_objects, damaged_name_slots_give_no_name) {
    const auto rows = small_tree();
    const Pack good = three_objects(rows, u"gFof3.dO9Px");
    const size_t content_at = good.d.size() - 112;
    const auto name_of_a = [&](const Pack& pack) {
        std::string out = "?";
        for (const bool typed : {true, false}) {
            const auto objects = typed ? read_content_objects(pack.d, kTypes, rows) : read_content_objects_untyped(pack.d);
            CHECK(objects.has_value());
            if (!objects) return out;
            const std::string name = content_code_name(*objects, 0).text;
            if (out != "?") CHECK(name == out);  // both rules agree on damaged bytes too
            out = name;
        }
        return out;
    };
    CHECK(name_of_a(good) == "gFof3.dO9Px");
    // The field points at bytes that are not a string slot.
    Pack unmarked = good;
    unmarked.put64(content_at + 24, 76);
    CHECK(name_of_a(unmarked).empty());
    // The slot holds a string number the pack does not have.
    Pack no_string = good;
    no_string.put32(content_at + 72, 7);
    CHECK(name_of_a(no_string).empty());
    // The slot would end past the content.
    Pack at_end = good;
    at_end.put64(content_at + 24, 110);
    const size_t fixups_field = 28 + 4 + 7 * 12;
    uint64_t rel = 0;
    std::memcpy(&rel, at_end.d.data() + fixups_field + 4, 8);
    at_end.put32(fixups_field + 4 + static_cast<size_t>(rel), 110);
    CHECK(name_of_a(at_end).empty());
    // The string pointer leaves the file, and a string cut off by the end of the file.
    const size_t strings_field = 28 + 4 + 9 * 12;
    std::memcpy(&rel, good.d.data() + strings_field + 4, 8);
    const size_t string_at = strings_field + 4 + static_cast<size_t>(rel);
    Pack far = good;
    far.put64(string_at, 0x7FFFFFFFFFFFull);
    CHECK(name_of_a(far).empty());
    Pack back = good;
    back.put64(string_at, static_cast<uint64_t>(-static_cast<int64_t>(string_at) - 64));
    CHECK(name_of_a(back).empty());
    Pack null_string = good;
    null_string.put64(string_at, 0);
    CHECK(name_of_a(null_string).empty());
}

namespace {

/// A pack for the users of the reader: object A (at 0) lists file 500, its part B (at 48, no
/// name) lists file 600 and holds A's name slot (at 100), object C (at 112) lists file 700
/// and has its own name. The pack carries the file table (500, 600, 700).
Pack files_pack() {
    Pack p;
    p.add_array(3, 3, words({35, 0, 0, 0xFFFFFFFF, 66, 48, 0, 0, 35, 112, 0, 0xFFFFFFFF}));
    p.add_array(4, 2, words({24, 136}));
    p.add_array(6, 3, words({32, 80, 148}));
    p.add_array(7, 2, words({100, 144}));
    // Two strings: 8-byte self-relative pointers, then 24 bytes of UTF-16 each.
    std::vector<uint8_t> strings(16 + 48, 0);
    const uint64_t first = 16, second = 8 + 24;
    std::memcpy(strings.data(), &first, 8);
    std::memcpy(strings.data() + 8, &second, 8);
    std::memcpy(strings.data() + 16, u"gFof3.dO9Px", 22);
    std::memcpy(strings.data() + 40, u"gFof3.AAAAA", 22);
    p.add_array(9, 2, strings);
    // The file table: pointers to pairs of 16-bit halves (id - 1 in base 0xff00, each + 0x100).
    std::vector<uint8_t> refs(24 + 12, 0);
    for (size_t i = 0; i < 3; ++i) {
        const uint64_t to = 24 + i * 4 - i * 8;
        const uint32_t id = 500 + static_cast<uint32_t>(i) * 100 - 1;
        const uint16_t pair[2] = {static_cast<uint16_t>(id % 0xff00 + 0x100), static_cast<uint16_t>(id / 0xff00 + 0x100)};
        std::memcpy(refs.data() + i * 8, &to, 8);
        std::memcpy(refs.data() + 24 + i * 4, pair, 4);
    }
    p.add_array(2, 3, refs);
    std::vector<uint8_t> content(160, 0);
    const auto put = [&content](size_t at, uint64_t v, size_t size) { std::memcpy(content.data() + at, &v, size); };
    put(16, 35, 4), put(24, 100, 8), put(32, 0, 4), put(40, 1, 4);              // A
    put(48 + 16, 66, 4), put(80, 1, 4), put(48 + 40, 2, 4), put(100, 0, 4);     // B, and A's slot
    put(112 + 16, 35, 4), put(136, 144, 8), put(144, 1, 4), put(148, 2, 4), put(152, 3, 4);  // C
    p.add_array(10, static_cast<uint32_t>(content.size()), content);
    return p;
}

} // namespace

// The old rule searched an object's own bytes for a code name: A got none, and B got A's by
// accident. Now A has its name, and B's file still shows the folder of the object it is part of.
CM_TEST(content_objects, a_long_chain_of_folders_keeps_its_paths_short) {
    std::vector<ContentNamespace> rows;
    for (uint32_t i = 0; i < 20000; ++i)
        rows.push_back({u"AAAAA", 2, i ? std::optional<uint32_t>(i - 1) : std::nullopt});
    size_t longest = 0;
    const ContentObjectIndex forward(rows, "", "");
    for (uint32_t i = 0; i < rows.size(); ++i) longest = std::max(longest, forward.folder(i).size());
    CHECK(longest > 60 * 7);
    CHECK(longest <= 64 * 7);
    std::reverse(rows.begin(), rows.end());
    for (uint32_t i = 0; i < rows.size(); ++i)
        rows[i].parent_index = i + 1 < rows.size() ? std::optional<uint32_t>(i + 1) : std::nullopt;
    const ContentObjectIndex backward(rows, "", "");
    for (uint32_t i = 0; i < rows.size(); ++i) {
        longest = std::max(longest, backward.folder(i).size());
        if (backward.folder(i).empty()) { CHECK(!"a folder without a path"); break; }
    }
    CHECK(longest <= 64 * 7);
    CHECK_EQ(backward.proven_folders(), 0u);
}

CM_TEST(content_objects, the_content_map_names_a_file_by_the_name_field_of_its_user) {
    namespace cmap = castlemist::cmap;
    cmap::clear();
    cmap::build_from_packs({{5, 0, files_pack().d}});
    CHECK_EQ(cmap::name_for_fileid(500), std::string("gFof3.dO9Px"));  // A: slot after its part
    CHECK_EQ(cmap::name_for_fileid(600), std::string("gFof3.dO9Px"));  // B: the name of A
    CHECK_EQ(cmap::name_for_fileid(700), std::string("gFof3.AAAAA"));  // C: its own
    cmap::clear();
}

CM_TEST(content_objects, a_parsed_pack_gives_each_object_its_code_name) {
    const auto pack = castlemist::cntc::parse_pack(files_pack().d, 5, 0);
    CHECK(pack.has_value());
    if (!pack) return;
    CHECK_EQ(pack->objects.size(), 3u);
    if (pack->objects.size() != 3) return;
    CHECK(pack->objects[0].code_name == "gFof3.dO9Px");
    CHECK_FALSE(pack->objects[0].name_from_owner);
    CHECK(pack->objects[0].strings.empty());  // the slot is not in A's bytes
    CHECK(pack->objects[1].code_name == "gFof3.dO9Px");
    CHECK(pack->objects[1].name_from_owner);
    CHECK(pack->objects[2].code_name == "gFof3.AAAAA");
    CHECK_FALSE(pack->objects[2].name_from_owner);
    // A search finds the owner by its name, never the part whose bytes hold the slot.
    CHECK(pack->objects[0].carries("gFof3.dO9Px"));
    CHECK(pack->objects[0].carries("gFof3.", true));
    CHECK_FALSE(pack->objects[0].carries("gFof3."));
    CHECK_FALSE(pack->objects[1].carries("gFof3.dO9Px"));
    CHECK_FALSE(pack->objects[1].carries("gFof3.", true));
    castlemist::cntc::Object plain;
    plain.strings = {{8, "Damage Multiplier"}};
    CHECK(plain.carries("Damage Multiplier"));
    CHECK(plain.carries("Damage", true));
}
