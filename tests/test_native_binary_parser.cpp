// BinaryParser's packfile mode (castlemist/native/BinaryParser.h), no game data.
//
// The parser reads a file level by level: open() builds the root and the chunks,
// expand() builds a node's children when they are wanted, and parse() builds
// everything. The tree must be the one the old one-pass parser built, which is
// kept unchanged in tests/reference_binary_parser.cpp as the oracle. Checked on
// a hand-built file of every field kind, on that file cut at every length, and
// on a few thousand damaged files.

#include "test_framework.h"

#include "castlemist/native/BinaryParser.h"
#include "reference_binary_parser.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using nlohmann::json;

namespace {

/// A template with every field kind, element kind and mistake the parser knows.
json test_template() {
    return json::parse(R"({
      "format": "gw2packfile",
      "chunks": { "TEST": { "1": "Root" }, "LIST": { "1": "Node" }, "GONE": { "1": "Nope" }, "ZERO": { "1": "Empty" } },
      "fileTypes": { "tstc": { "PAIR": { "3": "Pair" } } },
      "types": {
        "Empty": { "fields": [] },
        "Pair": { "fields": [ { "name": "x", "kind": "dword" }, { "name": "y", "kind": "word" } ] },
        "Node": { "fields": [ { "name": "value", "kind": "dword" },
                              { "name": "next", "kind": "ptr", "target": { "struct": "Node" } } ] },
        "Item": { "fields": [ { "name": "id", "kind": "dword" },
                              { "name": "sub", "kind": "array_ptr", "element": { "struct": "Pair" } },
                              { "name": "inner", "kind": "struct", "type": "Pair" },
                              { "name": "tags", "kind": "array", "count": 2, "element": "byte" } ] },
        "Root": { "fields": [
          { "name": "a", "kind": "dword" },
          { "name": "b", "kind": "float3" },
          { "name": "tok", "kind": "token32" },
          { "name": "inl", "kind": "struct", "type": "Pair" },
          { "name": "arr", "kind": "array", "count": 5, "element": "word" },
          { "name": "sarr", "kind": "array", "count": 3, "element": { "struct": "Pair" } },
          { "name": "p", "kind": "ptr", "target": { "struct": "Node" } },
          { "name": "pd", "kind": "ptr", "target": "qword" },
          { "name": "pdef", "kind": "ptr" },
          { "name": "v", "kind": "variant", "alternatives": [ "Pair", "Node" ] },
          { "name": "items", "kind": "array_ptr", "element": { "struct": "Item" } },
          { "name": "bytes", "kind": "array_ptr", "element": "byte" },
          { "name": "table", "kind": "ptr_array_ptr", "element": { "struct": "Pair" } },
          { "name": "names", "kind": "array_ptr", "element": "char_ptr" },
          { "name": "file", "kind": "filename" },
          { "name": "w", "kind": "wchar_ptr" },
          { "name": "s", "kind": "char_ptr" },
          { "name": "missing", "kind": "struct", "type": "Nope" },
          { "name": "odd", "kind": "mystery" },
          { "name": "marr", "kind": "array", "count": 2, "element": { "struct": "Nope" } },
          { "name": "uarr", "kind": "array", "count": 2, "element": "mystery" },
          { "name": "barr", "kind": "array", "count": 2, "element": 5 },
          { "name": "nocount", "kind": "array", "element": "byte" },
          { "name": "big", "kind": "array", "count": 4, "element": { "struct": "Item" } },
          { "name": "tail", "kind": "byte" }
        ] }
      }
    })");
}

struct Pack {
    std::vector<uint8_t> b;
    int ptr = 4;
    size_t here() const { return b.size(); }
    size_t reserve(size_t n) {
        const size_t at = b.size();
        b.resize(at + n);
        return at;
    }
    void set(size_t at, uint64_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    void point(size_t at, size_t target) { set(at, target - at, ptr); }
    size_t add(uint64_t v, int bytes) {
        const size_t at = reserve(static_cast<size_t>(bytes));
        set(at, v, bytes);
        return at;
    }
    size_t text(const char* s) {
        const size_t at = here();
        for (; *s; ++s) b.push_back(static_cast<uint8_t>(*s));
        b.push_back(0);
        return at;
    }
};

/// A whole file with one TEST chunk (every field kind filled in), a LIST chunk
/// whose last node points back at its first, and chunks with no usable schema.
std::vector<uint8_t> test_file(int ptr_bytes) {
    Pack k;
    k.ptr = ptr_bytes;
    k.b = {'P', 'F', static_cast<uint8_t>(ptr_bytes == 8 ? 5 : 1), 0, 0, 0, 12, 0, 't', 's', 't', 'c'};
    auto chunk = [&](const char* fourcc, uint16_t version) {
        const size_t at = k.here();
        for (int i = 0; i < 4; ++i) k.b.push_back(static_cast<uint8_t>(fourcc[i]));
        k.add(0, 4);          // size, set by close()
        k.add(version, 2);
        k.add(16, 2);         // header size
        k.add(0, 4);          // offset table (not read here)
        return at;
    };
    auto close = [&](size_t at) { k.set(at + 4, k.here() - at - 8, 4); };
    const size_t P = static_cast<size_t>(ptr_bytes);

    const size_t test = chunk("TEST", 1);
    size_t c = k.reserve(4 + 12 + 4 + 6 + 10 + 18 + 3 * P + (4 + P) * 5 + 3 * P + 4 * (16 + P) + 1);
    k.set(c, 7, 4); c += 4;                                  // a
    const float f3[3] = {1.5f, -2.0f, 0.25f};
    std::memcpy(k.b.data() + c, f3, 12); c += 12;            // b
    k.set(c, 0xDEADBEEF, 4); c += 4;                         // tok
    k.set(c, 11, 4); k.set(c + 4, 12, 2); c += 6;            // inl
    for (int i = 0; i < 5; ++i) k.set(c + 2 * i, 100 + i, 2);
    c += 10;                                                 // arr
    for (int i = 0; i < 3; ++i) { k.set(c + 6 * i, 20 + i, 4); k.set(c + 6 * i + 4, 30 + i, 2); }
    c += 18;                                                 // sarr
    const size_t f_p = c; c += P;
    const size_t f_pd = c; c += P;
    const size_t f_pdef = c; c += P;
    const size_t f_v = c; c += 4 + P;
    const size_t f_items = c; c += 4 + P;
    const size_t f_bytes = c; c += 4 + P;
    const size_t f_table = c; c += 4 + P;
    const size_t f_names = c; c += 4 + P;
    const size_t f_file = c; c += P;
    const size_t f_w = c; c += P;
    const size_t f_s = c; c += P;
    for (int i = 0; i < 4; ++i) {                            // big: four Items, no sub arrays
        k.set(c, 500 + i, 4);
        k.set(c + 4 + 4 + P, 600 + i, 4);
        c += 4 + (4 + P) + 6 + 2;
    }
    k.set(c, 0xAB, 1);                                       // tail

    // p -> Node{1} -> Node{2} -> null
    const size_t n1 = k.reserve(4 + P), n2 = k.reserve(4 + P);
    k.set(n1, 1, 4); k.set(n2, 2, 4);
    k.point(f_p, n1); k.point(n1 + 4, n2);
    k.point(f_pd, k.add(0x1122334455667788ull, 8));
    k.point(f_pdef, k.add(77, 4));
    // v: alternative 1 (Node)
    const size_t vn = k.reserve(4 + P);
    k.set(vn, 9, 4);
    k.set(f_v, 1, 4); k.point(f_v + 4, vn);
    // items: three Items, the second with two Pairs under it
    const size_t item_size = 4 + (4 + P) + 6 + 2;
    const size_t items = k.reserve(3 * item_size);
    for (int i = 0; i < 3; ++i) {
        const size_t it = items + static_cast<size_t>(i) * item_size;
        k.set(it, 40 + i, 4);
        k.set(it + 4 + 4 + P, 50 + i, 4);
        k.set(it + 4 + 4 + P + 6, 0x10 + i, 1);
    }
    k.set(f_items, 3, 4); k.point(f_items + 4, items);
    const size_t pairs = k.reserve(12);
    k.set(pairs, 61, 4); k.set(pairs + 6, 62, 4);
    k.set(items + item_size + 4, 2, 4); k.point(items + item_size + 8, pairs);
    // bytes: 300 of them
    const size_t bytes = k.reserve(300);
    for (int i = 0; i < 300; ++i) k.b[bytes + i] = static_cast<uint8_t>(i * 7);
    k.set(f_bytes, 300, 4); k.point(f_bytes + 4, bytes);
    // table: four entries, the second null, the fourth outside the file
    const size_t table = k.reserve(4 * P);
    const size_t t0 = k.reserve(6), t2 = k.reserve(6);
    k.set(t0, 71, 4); k.set(t2, 72, 4);
    k.point(table, t0); k.point(table + 2 * P, t2);
    k.set(table + 3 * P, 0x7FFFFFF0, ptr_bytes);
    k.set(f_table, 4, 4); k.point(f_table + 4, table);
    // names: two strings
    const size_t names = k.reserve(2 * P);
    k.point(names, k.text("first"));
    k.point(names + P, k.text("second"));
    k.set(f_names, 2, 4); k.point(f_names + 4, names);
    // file: a fileId reference (low, high, 0, 0); w: UTF-16; s: text
    const size_t fref = k.reserve(8);
    k.set(fref, 0x0123, 2); k.set(fref + 2, 0x0104, 2);
    k.point(f_file, fref);
    const size_t wide = k.here();
    for (const char* s = "wide"; *s; ++s) k.add(static_cast<uint8_t>(*s), 2);
    k.add(0, 2);
    k.point(f_w, wide);
    k.point(f_s, k.text("plain text"));
    close(test);

    // LIST: three nodes in a ring, so the reader must stop by depth.
    const size_t list = chunk("LIST", 1);
    const size_t ring = k.reserve(3 * (4 + P));
    for (int i = 0; i < 3; ++i) {
        const size_t at = ring + static_cast<size_t>(i) * (4 + P);
        k.set(at, 90 + i, 4);
        k.point(at + 4, ring + static_cast<size_t>((i + 1) % 3) * (4 + P));
    }
    close(list);

    const size_t pair = chunk("PAIR", 3);   // named by the file type's own table
    k.add(5, 4); k.add(6, 2);
    close(pair);
    close(chunk("GONE", 1));                // its type is not in the template
    const size_t gone = chunk("GONE", 1);
    k.add(1, 4);
    close(gone);
    const size_t zero = chunk("ZERO", 1);   // a type with no fields
    k.add(1, 4);
    close(zero);
    const size_t none = chunk("WHAT", 9);   // no schema
    k.add(1, 4);
    close(none);
    return k.b;
}

std::string where(const std::string& path, const ParsedNode& n) { return path + "/" + n.name; }

/// Fails unless @p got is @p want node for node. @p got may be unexpanded: it is
/// expanded through @p parser on the way, in two steps when it has many children.
void same_tree(const ParsedNode& want, ParsedNode& got, BinaryParser* parser, const std::string& path, size_t& nodes) {
    ++nodes;
    const std::string here = where(path, want);
    if (want.name != got.name) castlemist::test::fail(__FILE__, __LINE__, here + ": name '" + got.name + "'");
    if (want.typeName != got.typeName)
        castlemist::test::fail(__FILE__, __LINE__, here + ": type '" + got.typeName + "' for '" + want.typeName + "'");
    if (want.valueString != got.valueString)
        castlemist::test::fail(__FILE__, __LINE__,
                               here + ": value '" + got.valueString + "' for '" + want.valueString + "'");
    if (want.offset != got.offset)
        castlemist::test::fail(__FILE__, __LINE__, here + ": offset " + std::to_string(got.offset) + " for " +
                                                       std::to_string(want.offset));
    if (want.size != got.size)
        castlemist::test::fail(__FILE__, __LINE__,
                               here + ": size " + std::to_string(got.size) + " for " + std::to_string(want.size));
    if (want.children.size() != got.childCount())
        castlemist::test::fail(__FILE__, __LINE__, here + ": " + std::to_string(got.childCount()) + " children for " +
                                                       std::to_string(want.children.size()));
    if (want.isLeaf() != got.isLeaf()) castlemist::test::fail(__FILE__, __LINE__, here + ": leaf or not");
    if (parser && got.pending) {
        const size_t all = got.childCount();
        if (all > 3) {  // a first part, then the rest: the second call carries on where the first stopped
            if (parser->expand(got, all / 2) != all / 2) castlemist::test::fail(__FILE__, __LINE__, here + ": half");
            if (got.childCount() != all) castlemist::test::fail(__FILE__, __LINE__, here + ": count moved");
        }
        parser->expand(got);
    }
    if (got.pending) castlemist::test::fail(__FILE__, __LINE__, here + ": children not built");
    if (want.children.size() != got.children.size())
        castlemist::test::fail(__FILE__, __LINE__, here + ": built " + std::to_string(got.children.size()) + " of " +
                                                       std::to_string(want.children.size()));
    for (size_t i = 0; i < want.children.size(); ++i) same_tree(*want.children[i], *got.children[i], parser, here, nodes);
}

/// The old parser's tree for @p bytes against both readings of the new one.
/// Returns the tree's node count, 0 when the file is refused (by both).
size_t check_against_reference(const std::vector<uint8_t>& bytes, const json& tpl) {
    ParsedNodePtr want, whole, lazy;
    std::string want_err, whole_err, lazy_err;
    const bool want_ok = ReferenceBinaryParser().parse(bytes, tpl, want, want_err);
    const bool whole_ok = BinaryParser().parse(bytes, tpl, whole, whole_err);
    BinaryParser level;
    const bool lazy_ok = level.open(bytes, tpl, lazy, lazy_err);
    CHECK_EQ(whole_ok, want_ok);
    CHECK_EQ(lazy_ok, want_ok);
    CHECK_EQ(whole_err, want_err);
    CHECK_EQ(lazy_err, want_err);
    if (!want_ok) return 0;
    size_t nodes = 0, again = 0;
    same_tree(*want, *whole, nullptr, "", nodes);
    same_tree(*want, *lazy, &level, "", again);
    CHECK_EQ(nodes, again);
    return nodes;
}

bool has_value(const ParsedNode& n, const std::string& value) {
    if (n.valueString == value) return true;
    for (const auto& c : n.children)
        if (has_value(*c, value)) return true;
    return false;
}

const ParsedNode& child(const ParsedNode& n, const std::string& name) {
    for (const auto& c : n.children)
        if (c->name == name) return *c;
    castlemist::test::fail(__FILE__, __LINE__, "no child '" + name + "' under '" + n.name + "'");
}

} // namespace

CM_TEST(binary_parser, every_field_kind_reads_as_before) {
    const json tpl = test_template();
    for (int ptr : {4, 8}) {
        const std::vector<uint8_t> file = test_file(ptr);
        const size_t nodes = check_against_reference(file, tpl);
        // 300 bytes and the rest; with 8-byte pointers the ring's last node can point
        // back at its first (a 4-byte pointer only points forward), and the reader
        // follows it 200 structs deep.
        CHECK(nodes > (ptr == 8 ? size_t{900} : size_t{400}));

        // And a few rows by hand, so the oracle is not the only witness.
        ParsedNodePtr root;
        std::string err;
        CHECK(BinaryParser().parse(file, tpl, root, err));
        CHECK_EQ(root->children.size(), size_t{8});  // Header and seven chunks
        const ParsedNode& test = child(*root, "TEST  (v1)");
        CHECK_EQ(child(test, "a").valueString, std::string("7"));
        CHECK_EQ(child(test, "tok").valueString, std::string("0xDEADBEEF"));
        CHECK_EQ(child(test, "arr").children.size(), size_t{5});
        CHECK_EQ(child(test, "arr").children[4]->valueString, std::string("104"));
        CHECK_EQ(child(test, "p").children[0]->name, std::string("p*"));
        CHECK_EQ(child(child(*child(test, "p").children[0], "next"), "next*").children[0]->valueString, std::string("2"));
        CHECK_EQ(child(test, "v").valueString, std::string("index=1"));
        CHECK_EQ(child(test, "v").children[0]->typeName, std::string("Node"));
        CHECK_EQ(child(test, "items").valueString, std::string("count=3"));
        CHECK_EQ(child(*child(test, "items").children[1], "sub").children.size(), size_t{2});
        CHECK_EQ(child(test, "bytes").children.size(), size_t{300});
        CHECK_EQ(child(test, "bytes").children[299]->name, std::string("bytes[299]"));
        CHECK_EQ(child(test, "table").children.size(), size_t{2});
        CHECK_EQ(child(test, "table").children[1]->name, std::string("table[2]"));  // named by its table entry
        CHECK_EQ(child(test, "names").children[1]->valueString, std::string("second"));
        CHECK_EQ(child(test, "file").valueString, std::string("fileId=261156"));  // 0xFF00 * 0x104 + 0x123 - 0xFF00FF
        CHECK_EQ(child(test, "w").valueString, std::string("wide"));
        CHECK_EQ(child(test, "missing").valueString, std::string("(missing type: Nope)"));
        CHECK_EQ(child(test, "tail").valueString, std::string("171"));
        CHECK_EQ(child(*root, "PAIR  (v3)").children.size(), size_t{2});
        CHECK_EQ(child(*root, "WHAT  (v9)").valueString, std::string("(no schema for this chunk/version)"));
        CHECK_EQ(has_value(*root, "(max depth)"), ptr == 8);
    }
}

CM_TEST(binary_parser, a_file_cut_at_any_length_reads_as_before) {
    const json tpl = test_template();
    for (int ptr : {4, 8}) {
        const std::vector<uint8_t> file = test_file(ptr);
        for (size_t n = 0; n < file.size(); ++n) {
            const std::vector<uint8_t> cut(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(n));
            check_against_reference(cut, tpl);
        }
    }
}

CM_TEST(binary_parser, damaged_files_read_as_before) {
    const json tpl = test_template();
    uint32_t seed = 0x1234567u;
    auto next = [&] {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };
    size_t read = 0, nodes = 0;
    // The whole file with bytes changed, and files of mostly small numbers, where a
    // pointer or a count often lands inside the file.
    for (int round = 0; round < 3000; ++round) {
        std::vector<uint8_t> file;
        if (round % 2 == 0) {
            file = test_file(round % 4 == 0 ? 4 : 8);
            for (int flips = 1 + static_cast<int>(next() % 6); flips > 0; --flips)
                file[12 + next() % (file.size() - 12)] = static_cast<uint8_t>(next() % 5 == 0 ? next() : next() % 48);
        } else {
            const size_t len = 28 + next() % 400;
            file = {'P', 'F', static_cast<uint8_t>(next() % 8), 0, 0, 0, 12, 0, 't', 's', 't', 'c',
                    'T', 'E', 'S', 'T', 0, 0, 0, 0, 1, 0, 16, 0, 0, 0, 0, 0};
            file[16] = static_cast<uint8_t>(len - 20);
            file[17] = static_cast<uint8_t>((len - 20) >> 8);
            while (file.size() < len) {
                const uint32_t r = next() % 100;
                file.push_back(r < 60 ? 0 : r < 95 ? static_cast<uint8_t>(next() % 40) : static_cast<uint8_t>(next()));
            }
        }
        const size_t n = check_against_reference(file, tpl);
        if (n) ++read;
        nodes += n;
    }
    CHECK(read > 2500);
    CHECK(nodes > 100000);
}

CM_TEST(binary_parser, open_builds_only_what_is_asked_for) {
    // One chunk whose root has a 2 000 000-byte array: open() must not build its rows.
    json tpl = json::parse(R"({ "format": "gw2packfile", "chunks": { "DATA": { "1": "Blob" } },
        "types": { "Blob": { "fields": [ { "name": "bytes", "kind": "array_ptr", "element": "byte" },
                                         { "name": "after", "kind": "dword" } ] } } })");
    const uint32_t count = 2000000;
    std::vector<uint8_t> file = {'P', 'F', 1, 0, 0, 0, 12, 0, 'd', 'a', 't', 'a', 'D', 'A', 'T', 'A', 0, 0, 0, 0, 1, 0, 16, 0, 0, 0, 0, 0};
    const size_t root = file.size();
    file.resize(root + 12 + count);
    std::memcpy(file.data() + root, &count, 4);
    const uint32_t rel = 8, after = 99;
    std::memcpy(file.data() + root + 4, &rel, 4);
    std::memcpy(file.data() + root + 8, &after, 4);
    for (uint32_t i = 0; i < count; ++i) file[root + 12 + i] = static_cast<uint8_t>(i);

    auto bytes = std::make_shared<const std::vector<uint8_t>>(std::move(file));
    std::string err;
    std::shared_ptr<ParsedFile> pf = ParsedFile::open(bytes, std::make_shared<const json>(tpl), err);
    CHECK(pf != nullptr);
    ParsedNode& chunk = *pf->root()->children[1];
    CHECK(chunk.children.empty());
    CHECK_EQ(chunk.childCount(), size_t{2});
    CHECK_FALSE(chunk.isLeaf());
    CHECK_EQ(pf->expand(chunk), size_t{2});
    ParsedNode& arr = *chunk.children[0];
    CHECK_EQ(arr.valueString, std::string("count=2000000"));
    CHECK_EQ(arr.childCount(), size_t{2000000});
    CHECK(arr.children.empty());
    CHECK_EQ(chunk.children[1]->valueString, std::string("99"));

    CHECK_EQ(pf->expand(arr, 10), size_t{10});
    CHECK_EQ(arr.children.size(), size_t{10});
    CHECK_EQ(arr.childCount(), size_t{2000000});
    CHECK_EQ(arr.children[9]->name, std::string("bytes[9]"));
    CHECK_EQ(arr.children[9]->valueString, std::string("9"));
    CHECK_EQ(arr.children[9]->offset, root + 12 + 9);
    CHECK_EQ(pf->expand(arr, 5), size_t{10});   // never fewer than it has
    CHECK_EQ(pf->expand(arr, 20000), size_t{20000});
    CHECK_EQ(arr.children[19999]->valueString, std::string("31"));  // 19999 & 255
    CHECK(arr.pending != nullptr);

    // Not a packfile, or no template: refused with the parser's own words.
    const auto junk = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>(64, 0x41));
    CHECK(ParsedFile::open(junk, std::make_shared<const json>(tpl), err) == nullptr);
    CHECK_EQ(err, std::string("Not a PF packfile (missing 'PF' signature)."));
    CHECK(ParsedFile::open(bytes, nullptr, err) == nullptr);
}

namespace {
/// Every child asked for by its number, the last first, is the one the whole reading has.
void same_by_number(const ParsedNode& want, ParsedNode& got, BinaryParser& parser, const std::string& path) {
    const std::string here = where(path, want);
    if (want.name != got.name || want.valueString != got.valueString || want.offset != got.offset)
        castlemist::test::fail(__FILE__, __LINE__, here + ": is '" + got.name + "'");
    if (const auto e = parser.elements(got))
        for (size_t i = 0; i < want.children.size(); ++i)
            if (want.children[i]->offset != e->at + i * e->each) castlemist::test::fail(__FILE__, __LINE__, here + ": element " + std::to_string(i));
    for (size_t i = want.children.size(); i-- > 0;) {
        const ParsedNodePtr c = parser.childAt(got, i);
        if (!c) castlemist::test::fail(__FILE__, __LINE__, here + ": no child " + std::to_string(i));
        same_by_number(*want.children[i], *c, parser, here);
    }
    if (parser.childAt(got, want.children.size())) castlemist::test::fail(__FILE__, __LINE__, here + ": one child too many");
}
} // namespace

CM_TEST(binary_parser, one_child_at_a_time) {
    const json tpl = test_template();
    for (const int ptr : {4, 8}) {
        const std::vector<uint8_t> bytes = test_file(ptr);
        ParsedNodePtr whole, lazy;
        std::string err;
        CHECK(BinaryParser().parse(bytes, tpl, whole, err));
        BinaryParser parser;
        CHECK(parser.open(bytes, tpl, lazy, err));
        same_by_number(*whole, *lazy, parser, "");
    }
}

CM_TEST(binary_parser, linear_templates_are_read_whole_by_open) {
    const json tpl = json::parse(R"({ "name": "Tiny", "fields": [ { "name": "n", "type": "uint8" },
        { "name": "v", "type": "uint16", "count": "n" }, { "name": "s", "type": "cstring" } ] })");
    const auto bytes = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{2, 1, 0, 2, 0, 'h', 'i', 0});
    std::string err;
    const auto pf = ParsedFile::open(bytes, std::make_shared<const json>(tpl), err);
    CHECK(pf != nullptr);
    CHECK_EQ(pf->root()->children.size(), size_t{3});
    CHECK(pf->root()->pending == nullptr);
    CHECK_EQ(pf->root()->children[1]->valueString, std::string("[1, 2]"));
    CHECK_EQ(pf->root()->children[2]->valueString, std::string("hi"));
    ParsedNodePtr want;
    std::string want_err;
    CHECK(ReferenceBinaryParser().parse(*bytes, tpl, want, want_err));
    size_t nodes = 0;
    same_tree(*want, *pf->root(), nullptr, "", nodes);
    CHECK_EQ(nodes, size_t{4});
}
