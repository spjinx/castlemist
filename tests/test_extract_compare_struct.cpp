// The field compare of two packfiles (castlemist/extract/struct_compare.h), on made-up files.

#include "test_framework.h"

#include "castlemist/extract/struct_compare.h"

#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

using namespace castlemist::extract;

namespace {

std::shared_ptr<const nlohmann::json> test_template() {
    static const auto tpl = std::make_shared<const nlohmann::json>(nlohmann::json::parse(R"({
      "format": "gw2packfile",
      "chunks": { "MAIN": { "1": "Root", "2": "Root2" } },
      "types": {
        "Pair": { "fields": [ { "name": "x", "kind": "dword" }, { "name": "y", "kind": "dword" } ] },
        "Item": { "fields": [ { "name": "itemId", "kind": "dword" }, { "name": "value", "kind": "dword" },
                              { "name": "name", "kind": "char_ptr" } ] },
        "Root": { "fields": [
          { "name": "flags", "kind": "dword" }, { "name": "scale", "kind": "float" },
          { "name": "items", "kind": "array_ptr", "element": { "struct": "Item" } },
          { "name": "numbers", "kind": "array_ptr", "element": "dword" },
          { "name": "pairs", "kind": "array_ptr", "element": { "struct": "Pair" } },
          { "name": "sub", "kind": "ptr", "target": { "struct": "Pair" } } ] },
        "Root2": { "fields": [
          { "name": "flags", "kind": "dword" }, { "name": "added", "kind": "dword" }, { "name": "scale", "kind": "float" },
          { "name": "items", "kind": "array_ptr", "element": { "struct": "Item" } },
          { "name": "numbers", "kind": "array_ptr", "element": "dword" },
          { "name": "pairs", "kind": "array_ptr", "element": { "struct": "Pair" } },
          { "name": "sub", "kind": "ptr", "target": { "struct": "Pair" } } ] }
      } })"));
    return tpl;
}

struct Item {
    uint32_t id, value;
    std::string name;
};

/// What a made-up file holds.
struct File {
    int version = 1;
    uint32_t flags = 7;
    float scale = 1.5f;
    std::vector<Item> items{{10, 1, "ten"}, {20, 2, "twenty"}, {30, 3, "thirty"}, {40, 4, "forty"}};
    std::vector<uint32_t> numbers{5, 6, 7, 8, 9, 10};
    std::vector<uint32_t> pairs{1, 2, 3, 4, 5, 6};   // three of them
    bool sub = true;
    size_t gap = 0;   // unused bytes, so that everything after them lies elsewhere

    std::shared_ptr<const std::vector<uint8_t>> bytes() const {
        std::vector<uint8_t> b{'P', 'F', 1, 0, 0, 0, 12, 0, 't', 's', 't', 'c', 'M', 'A', 'I', 'N', 0, 0, 0, 0, static_cast<uint8_t>(version), 0, 16, 0, 0, 0, 0, 0};
        const auto set = [&](size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); };
        const auto add = [&](uint32_t v) {
            const size_t at = b.size();
            b.resize(at + 4);
            set(at, v);
            return at;
        };
        std::vector<std::pair<size_t, std::function<void()>>> later;
        const auto list = [&](size_t n, std::function<void()> write) {
            add(static_cast<uint32_t>(n));
            const size_t at = add(0);
            if (n) later.emplace_back(at, std::move(write));
        };
        add(flags);
        if (version == 2) add(99);
        uint32_t bits;
        std::memcpy(&bits, &scale, 4);
        add(bits);
        list(items.size(), [&] {
            std::vector<size_t> names;
            for (const Item& i : items) add(i.id), add(i.value), names.push_back(add(0));
            for (size_t i = 0; i < items.size(); ++i) {
                set(names[i], static_cast<uint32_t>(b.size() - names[i]));
                b.insert(b.end(), items[i].name.c_str(), items[i].name.c_str() + items[i].name.size() + 1);
            }
        });
        list(numbers.size(), [&] { for (const uint32_t v : numbers) add(v); });
        list(pairs.size() / 2, [&] { for (const uint32_t v : pairs) add(v); });
        const size_t at = add(0);
        if (sub) later.emplace_back(at, [&] { add(70), add(71); });
        b.resize(b.size() + gap);
        for (const auto& [where, write] : later) {
            set(where, static_cast<uint32_t>(b.size() - where));
            write();
        }
        set(16, static_cast<uint32_t>(b.size() - 20));
        return std::make_shared<const std::vector<uint8_t>>(std::move(b));
    }
};

constexpr uint64_t kFields = 2 + 4 * 3 + 6 + 3 * 2 + 2;   // of the file above

std::shared_ptr<StructCompare> compare(const File& a, const File& b, CompareProgress* progress = nullptr) {
    std::string error;
    auto r = compare_structs(a.bytes(), b.bytes(), test_template(), error, progress);
    CHECK_EQ(error, std::string());
    return r;
}

/// "path: left|right" of every difference; a part one side lacks has "only".
std::vector<std::string> said(const std::shared_ptr<StructCompare>& r) {
    std::vector<std::string> out;
    for (const FieldChange& c : list_changes(*r, 100)) {
        const char* what = c.state == FieldState::OnlyLeft ? " only left" : c.state == FieldState::OnlyRight ? " only right" : c.moved ? " moved" : "";
        out.push_back(c.path + what + ": " + c.left + "|" + c.right);
    }
    return out;
}

std::vector<std::string> names(const FieldRows& rows) {
    std::vector<std::string> out;
    for (size_t i = 0; i < rows.size(); ++i) out.push_back(std::string(static_cast<size_t>(rows.row(i).depth), ' ') + rows.text(i).name);
    return out;
}

using Lines = std::vector<std::string>;

void check_lines(const Lines& got, const Lines& want, int line) {
    if (got == want) return;
    std::string all;
    for (const std::string& s : got) all += "\n    " + s;
    castlemist::test::fail(__FILE__, line, "got" + all);
}

} // namespace

CM_TEST(compare_struct, equal_files_and_equal_fields) {
    File a, b;
    std::shared_ptr<StructCompare> r = compare(a, b);
    CHECK(r->root.state == FieldState::Equal);
    CHECK_FALSE(r->bytes_differ);
    CHECK(r->root.fields >= kFields);
    CHECK(list_changes(*r, 10).empty());
    b.gap = 12;   // everything lies elsewhere: no field differs
    r = compare(a, b);
    CHECK(r->root.state == FieldState::Equal);
    CHECK(r->bytes_differ);
}

CM_TEST(compare_struct, changed_values) {
    File a, b;
    b.flags = 8;
    b.scale = 1.50000012f;   // reads the same with six digits
    b.items[2].value = 33;
    b.items[3].name = "fourty";
    b.numbers[4] = 90;
    b.pairs[3] = 40;
    const auto r = compare(a, b);
    CHECK_EQ(r->root.differ, uint64_t{6});
    check_lines(said(r),
                {"MAIN / flags: 7|8", "MAIN / scale: 1.5 (00 00 C0 3F)|1.5 (01 00 C0 3F)", "MAIN / items / items[2] / value: 3|33",
                 "MAIN / items / items[3] / name: forty|fourty", "MAIN / numbers / numbers[4]: 9|90", "MAIN / pairs / pairs[1] / y: 4|40"},
                __LINE__);
}

CM_TEST(compare_struct, records_are_matched_by_their_id) {
    File a, b;
    b.items.insert(b.items.begin() + 1, Item{15, 5, "fifteen"});
    b.items.erase(b.items.begin() + 3);   // 30
    check_lines(said(compare(a, b)),
                {"MAIN / items / items[1] only right: |", "MAIN / items / items[2] only left: |"}, __LINE__);
    // In another order.
    b = File{};
    std::swap(b.items[0], b.items[3]);
    b.items[3].value = 11;
    const auto r = compare(a, b);
    check_lines(said(r),
                {"MAIN / items / items[0 \u2192 3] moved: |", "MAIN / items / items[0 \u2192 3] / value: 1|11", "MAIN / items / items[3 \u2192 0] moved: |"},
                __LINE__);
}

CM_TEST(compare_struct, lists_without_an_id_are_matched_by_place_and_from_the_end) {
    File a, b;
    b.numbers = {5, 6, 60, 7, 8, 9, 10};
    b.pairs = {3, 4, 5, 6};
    check_lines(said(compare(a, b)), {"MAIN / numbers / numbers[2] only right: |60", "MAIN / pairs / pairs[0] only left: |"}, __LINE__);
}

CM_TEST(compare_struct, another_version_of_the_struct) {
    File a, b;
    b.version = 2;
    const auto r = compare(a, b);
    check_lines(said(r), {"MAIN: version 1|version 2", "MAIN / added only right: |99"}, __LINE__);
    CHECK_EQ(r->root.differ, uint64_t{2});
}

CM_TEST(compare_struct, a_part_one_side_lacks) {
    File a, b;
    b.sub = false;
    b.items.clear();
    const auto r = compare(a, b);
    CHECK_EQ(r->root.differ, uint64_t{14});
    const std::vector<FieldChange> list = list_changes(*r, 10);
    CHECK_EQ(list.size(), size_t{2});
    CHECK_EQ(list[0].fields, uint64_t{12});
    CHECK_EQ(list[0].left, std::string("4 entries"));
    CHECK_EQ(list[0].right, std::string("empty"));
    CHECK_EQ(list[1].right, std::string("none"));
}

CM_TEST(compare_struct, rows_open_at_the_differences) {
    File a, b;
    b.items[2].value = 33;
    b.numbers[5] = 1;
    FieldRows rows(compare(a, b));
    Lines all = names(rows);
    all.erase(all.begin());   // the file's header
    check_lines(all,
                {"MAIN", " flags", " scale", " items", "  items[0]", "  items[1]", "  items[2]", "   itemId", "   value", "   name", "  items[3]",
                 " numbers", "  5 equal", "  numbers[5]", " pairs", " sub"},
                __LINE__);
    CHECK_EQ(rows.text(4).note, std::string("1 of 12 differ"));

    rows.set_changes_only(true);
    check_lines(names(rows), {"MAIN", " items", "  items[2]", "   value", " numbers", "  numbers[5]"}, __LINE__);
    CHECK_EQ(rows.next_change(-1), 3);
    CHECK_EQ(rows.next_change(3), 5);
    CHECK_EQ(rows.next_change(5), -1);
    CHECK_EQ(rows.previous_change(5), 3);
    CHECK_EQ(rows.previous_change(3), -1);
    CHECK_EQ(rows.previous_change(-1), 5);

    // Closed by hand: the next one opens it again.
    rows.toggle(0);
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows.text(static_cast<size_t>(rows.previous_change(-1))).name, std::string("numbers[5]"));
    rows.toggle(0);
    CHECK_EQ(rows.next_change(-1), 1 + 2);

    // The folded equal ones open too.
    rows.set_changes_only(false);
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows.row(i).kind == FieldRows::Row::Kind::Equal) {
            rows.toggle(i);
            CHECK_EQ(rows.text(i + 1).name, std::string("numbers[0]"));
            CHECK_EQ(rows.text(i + 5).left, std::string("9"));
            CHECK_EQ(rows.text(i + 6).name, std::string("numbers[5]"));
            break;
        }
}

CM_TEST(compare_struct, long_lists_come_in_steps) {
    File a, b;
    a.numbers.assign(5000, 1);
    b.numbers.assign(5000, 2);
    b.numbers.resize(5500, 3);
    const auto r = compare(a, b);
    CHECK_EQ(r->root.differ, uint64_t{5500});
    CHECK(r->root.children.back().children.at(3).children.size() < 5);   // runs, not one for each
    FieldRows rows(r);
    rows.set_changes_only(true);
    int at = -1, seen = 0;
    while ((at = rows.next_change(at)) >= 0) ++seen;
    CHECK_EQ(seen, 5500);
    CHECK_EQ(rows.text(rows.size() - 1).right, std::string("3"));
    rows.toggle(0);
    rows.toggle(0);
    seen = 0;
    while ((at = rows.previous_change(at)) >= 0) ++seen;
    CHECK_EQ(seen, 5500);
}

CM_TEST(compare_struct, stops_and_refuses) {
    CompareProgress progress;
    progress.stop = true;
    std::string error;
    CHECK(compare_structs(File{}.bytes(), File{}.bytes(), test_template(), error, &progress) == nullptr);
    CHECK(error.empty());
    CHECK(compare_structs(File{}.bytes(), std::make_shared<const std::vector<uint8_t>>(40, uint8_t{1}), test_template(), error) == nullptr);
    CHECK_FALSE(error.empty());
    CHECK(key_rank("guid") > 0 && key_rank("guid") < key_rank("boneName"));
    CHECK(key_rank("textureFileId") > 0);
    CHECK_EQ(key_rank("grid"), 0);
    CHECK_EQ(key_rank("value"), 0);
}
