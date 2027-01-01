/// @file
/// @brief Which of a file's names a list shows (src/ui/detail/text_names.h): the order of
///        the sources.

#include "test_framework.h"

#include "detail/text_names.h"

#include <cstring>
#include <map>

namespace ui = castlemist::ui;
namespace cmap = castlemist::cmap;

namespace {

/// A name table with the texts "Item text", "Hidden text" and "Trait text", by (type, id).
cmap::ContentTextNames table(std::map<std::pair<uint32_t, uint32_t>, std::string> names) {
    std::string b;
    const auto put32 = [&](uint32_t v) { b.append(reinterpret_cast<const char*>(&v), 4); };
    put32(uint32_t(names.size()));
    for (const auto& [k, n] : names) b += char(n.size()), b += n;
    put32(uint32_t(names.size()));
    uint32_t i = 0;
    for (const auto& [k, n] : names) put32(k.second), put32(k.first), put32(i++);
    put32(0);   // no minor names
    std::span<const char> in(b);
    cmap::ContentTextNames out;
    CHECK(out.load(in));
    return out;
}

/// The API's answers: a missing id was never asked for.
ui::NameLookup api(const std::map<uint32_t, std::string>& items) {
    return [&items](uint32_t type, uint32_t id) -> const std::string* {
        const auto it = items.find(id);
        return type != 35 || it == items.end() ? nullptr : &it->second;
    };
}

} // namespace

CM_TEST(text_names, an_object_the_api_names_comes_before_every_text) {
    const std::map<uint32_t, std::string> items{{1, ""}, {2, "Banded Helm"}};
    const auto text = table({{{35, 1}, "Omega Test Heavy Helm"}, {{35, 3}, "Item text"}, {{77, 4}, "Trait text"}});
    const ui::NameChoice c = ui::choose_name({{35, 1}, {35, 2}, {35, 3}, {77, 4}}, api(items), text);
    CHECK_EQ(c.name, std::string("Banded Helm"));
    CHECK_EQ(c.of.id, 2u);
    CHECK_EQ(c.others, size_t{3});
    CHECK(c.unknown.empty());
}

CM_TEST(text_names, a_hidden_objects_text_comes_last) {
    const std::map<uint32_t, std::string> items{{1, ""}};
    const auto text = table({{{35, 1}, "Omega Test Heavy Helm"}, {{35, 3}, "Item text"}, {{77, 4}, "Trait text"}});
    CHECK_EQ(ui::choose_name({{35, 1}, {35, 3}, {77, 4}}, api(items), text).name, std::string("Item text"));
    CHECK_EQ(ui::choose_name({{35, 1}, {77, 4}}, api(items), text).name, std::string("Trait text"));
    CHECK_EQ(ui::choose_name({{35, 1}}, api(items), text).name, std::string("Omega Test Heavy Helm"));
}

CM_TEST(text_names, a_text_shows_at_once_and_the_api_is_still_asked) {
    const auto text = table({{{35, 3}, "Trident"}});
    const ui::NameChoice c = ui::choose_name({{35, 3}, {35, 9}}, api({}), text);
    CHECK_EQ(c.name, std::string("Trident"));
    CHECK_EQ(c.unknown.size(), size_t{2});
}

CM_TEST(text_names, a_type_without_names_does_not_count) {
    const auto text = table({{{77, 4}, "Dueling"}});
    const ui::NameChoice c = ui::choose_name({{43, 1}, {77, 4}, {199, 6}, {240, 7}}, api({}), text);
    CHECK_EQ(c.name, std::string("Dueling"));
    CHECK_EQ(c.others, size_t{0});
    CHECK(ui::choose_name({{43, 1}}, api({}), text).name.empty());
}

CM_TEST(text_names, a_profession_follows_the_name_and_a_pictures_use_follows_that) {
    // Trait 4 is a mesmer's, skill 5 a mesmer's and a thief's, specialization 6 a mesmer's.
    std::string b;
    const auto put = [&](auto v) { b.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(uint32_t{4});
    const auto row = [&](uint64_t type, uint32_t id, uint16_t mask) { put(type << 32 | id), put(mask); };
    row(64, 5, 1 << 3 | 1 << 7), row(64, 7, 0x1FF), row(77, 4, 1 << 3), row(386, 6, 1 << 3);
    put(uint32_t{2});
    put(uint32_t{100}), put(uint8_t{1}), put(uint32_t{200}), put(uint8_t{2});
    std::span<const char> in(b);
    cmap::ContentProfessions p;
    CHECK(p.load(in));
    CHECK_EQ(ui::profession_suffix(p, {77, 4}, "Hard to Catch", 1), std::string(" [Mesmer]"));
    CHECK_EQ(ui::profession_suffix(p, {64, 5}, "Dodge", 1), std::string(" [Mesmer, Thief]"));
    CHECK_EQ(ui::profession_suffix(p, {64, 7}, "Bandage", 1), std::string());   // everyone's
    CHECK_EQ(ui::profession_suffix(p, {77, 4}, "Mesmer Training", 1), std::string());
    CHECK_EQ(ui::profession_suffix(p, {386, 6}, "Dueling", 100), std::string(" [Mesmer], icon"));
    CHECK_EQ(ui::profession_suffix(p, {386, 6}, "Dueling", 200), std::string(" [Mesmer], background"));
    CHECK_EQ(ui::profession_suffix(p, {77, 4}, "Dueling", 200), std::string(" [Mesmer]"));   // a trait's use of it is not known
    CHECK_EQ(ui::profession_suffix(p, {35, 4}, "Sword", 1), std::string());
}

CM_TEST(text_names, a_search_can_name_a_profession) {
    CHECK_EQ(ui::profession_query(L"mesmer").mask, uint16_t(1 << 3));
    CHECK(ui::profession_query(L"mesmer").rest.empty());
    const ui::ProfessionQuery q = ui::profession_query(L"hard to catch [mesmer]");
    CHECK_EQ(q.mask, uint16_t(1 << 3));
    CHECK(q.rest == L"hard to catch");
    CHECK_EQ(ui::profession_query(L"mesmers").mask, uint16_t{0});
    CHECK_EQ(ui::profession_query(L"dueling").mask, uint16_t{0});
    CHECK(ui::gadget_query(L"gadget") && ui::gadget_query(L"gadgets") && !ui::gadget_query(L"asura gadget"));
}

CM_TEST(text_names, profession_pictures_take_the_file_number_of_the_address) {
    const auto got = ui::profession_pictures(R"([
        {"name": "Guardian", "icon": "https://x/file/AB12/156634.png", "icon_big": "https://x/file/CD/156633.png"},
        {"name": "Thief", "icon": 7, "icon_big": "none"}, 3, {"icon": "https://x/1.png"}])");
    CHECK((got == std::vector<std::pair<uint32_t, std::string>>{{156634, "Guardian"}, {156633, "Guardian"}}));
    CHECK(ui::profession_pictures("<html>").empty());
    CHECK(ui::profession_pictures("{}").empty());
}

CM_TEST(text_names, a_minor_name_counts_every_user_of_the_file) {
    using Names = std::vector<cmap::ContentTextNames::FileName>;
    CHECK_EQ(ui::minor_others(96, Names{{13359, 199, 1, 0}}), size_t{95});   // one name, 96 users
    CHECK_EQ(ui::minor_others(1, Names{{1, 293, 2, 0}, {1, 293, 1, 1}}), size_t{2});   // three share an id
    CHECK_EQ(ui::minor_others(1, Names{{1, 199, 1, 0}}), size_t{0});
    CHECK_EQ(ui::minor_others(0, Names{}), size_t{0});
}

CM_TEST(text_names, lists_of_the_web_api_give_numbers_and_names) {
    const auto got = ui::api_list_names(R"([
        {"id": 15, "name": "Fear Not This Night", "level": 80}, {"id": 16, "name": ""}, {"id": 17}, 3,
        {"id": "215AAA0F-CDAC-4F93-86DA-C155A99B5784", "name": "My Story", "order": 1}])");
    CHECK((got == std::vector<std::pair<uint32_t, std::string>>{
        {15, "Fear Not This Night"}, {ui::api_list_number("215aaa0f-cdac-4f93-86da-c155a99b5784"), "My Story"}}));
    CHECK(ui::api_list_number("A") != ui::api_list_number("B"));
    CHECK(ui::api_list_names("<html>").empty());
    CHECK(ui::api_list_names("{}").empty());
}
