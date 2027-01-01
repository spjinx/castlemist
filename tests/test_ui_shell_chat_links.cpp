/// @file
/// @brief Tools > All chat links (castlemist/ui/shell_chat_links.h): its search, marks and
///        order, and the window's model over a small content database.

#include "test_framework.h"

#include "castlemist/ui/shell_chat_links.h"
#include "chat_link_fixture.h"

#include <algorithm>
#include <atomic>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using By = LinkSearch::By;

const std::unordered_map<uint32_t, std::string> kMaps{{15, "Queensdale"}};

// By kind and id.
std::vector<std::string> names_of(const chat::LinkList& l) {
    std::vector<std::string> out(l.rows().size());
    const auto put = [&](size_t kind, uint32_t id, const char* name) { out[static_cast<size_t>(l.find(kind, id))] = name; };
    put(chat::kItemLinks, 100, "Iron Sword");
    put(chat::kItemLinks, 101, "Sigil of Fire 200");
    put(chat::kItemLinks, 102, "Sword of Nothing");
    put(chat::kRecipeLinks, 300, "Iron Sword");
    put(chat::kSkinLinks, 200, "Dreamer");
    put(chat::kMapPointLinks, 400, "\xC3\x89toile Waypoint");
    return out;
}

std::shared_ptr<const NamedLinks> links() {
    static const auto list = test::LinkContent().load().list;
    return name_links(list, names_of(*list), kMaps);
}

std::string ids(const NamedLinks& n, const LinkView& v) {
    std::string s;
    for (uint32_t i : v.rows) s += (s.empty() ? "" : " ") + std::to_string(n.list->rows()[i].id);
    return s;
}
std::string found(const std::string& typed, int kind = -1, int mark = -1) {
    const auto n = links();
    LinkQuery q;
    q.kind = kind;
    q.mark = mark;
    q.search = parse_link_search(typed);
    return ids(*n, view_links(*n, q));
}

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}

struct Source : ContentTreeSource {
    test::LinkContent content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

struct App {
    std::atomic<int> icon_side{0};   // what the last icon was read at
    uint64_t archive = 1, epoch = 1;
    bool open = true;
    std::vector<cmap::ContentRef> wanted;
    std::vector<uint32_t> files, opened_maps;
    std::vector<cschema::ContentObjectId> objects;
    std::string trait;   // its name, once asked for
    ChatLinkTool::Host host() {
        ChatLinkTool::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return open ? std::make_unique<Source>() : nullptr; };
        h.prepare = [](HWND) {};
        h.map_ready = [] { return true; };
        h.names_epoch = [this] { return epoch; };
        h.names = [](const chat::LinkList& l, const std::atomic<bool>&) { return names_of(l); };
        h.name = [this](uint32_t type, uint32_t) -> std::optional<std::string> {
            if (type == 77) return trait.empty() ? std::nullopt : std::optional(trait);
            return std::string();
        };
        h.want_names = [this](const std::vector<cmap::ContentRef>& refs) { wanted.insert(wanted.end(), refs.begin(), refs.end()); };
        h.maps = [] { return kMaps; };
        h.maps_serial = [] { return uint64_t(1); };
        h.facts = [](const chat::LinkRow&) { return std::string("fact"); };
        // An item has a picture, and what it gives a model.
        h.files = [](uint32_t type, uint32_t id) { return type == 35 && id == 100 ? std::vector<uint32_t>{7} : std::vector<uint32_t>{}; };
        h.given_files = [](uint32_t item) { return item == 100 ? std::vector<uint32_t>{8, 9} : std::vector<uint32_t>{}; };
        h.file_kind = [](uint32_t f) { return f == 7 ? ChatLinkTool::FileKind::Picture : f == 9 ? ChatLinkTool::FileKind::Model : ChatLinkTool::FileKind::Other; };
        h.read_icon = [this](Gw2Dat*, const std::vector<uint32_t>&, int side) {
            icon_side = side;
            return ChatLinkTool::Icon{1, 1, {1, 2, 3, 4}};
        };
        h.read_picture = [](Gw2Dat*, const std::vector<uint32_t>&) { return ripper::ImageRgba{1, 1, {1, 2, 3, 4}}; };
        h.read_texts = [](Gw2Dat*, const std::vector<chat::TextAsk>& asks) { return std::vector<chat::TextAnswer>(asks.size()); };
        h.dye_rgb = [](uint32_t) { return std::optional<uint32_t>(); };
        h.all_names = [](uint32_t) { return std::vector<std::pair<uint32_t, std::string>>(); };
        h.open_file = [this](uint32_t f) { files.push_back(f); };
        h.open_map = [this](uint32_t m) {
            opened_maps.push_back(m);
            return true;
        };
        h.open_object = [this](const cschema::ContentObjectId& id) { objects.push_back(id); };
        return h;
    }
};

bool settled(ChatLinkTool& t) { return pump_until([&] { return !t.busy(); }); }
std::string shown(ChatLinkTool& t) {
    std::string s;
    for (size_t i = 0; i < t.row_count(); ++i) s += (s.empty() ? "" : " ") + t.row(i).id;
    return s;
}
} // namespace

CM_TEST(ui_chat_links, the_search_box_tells_links_numbers_and_words_apart) {
    CHECK(parse_link_search("  ").by == By::Nothing);
    const LinkSearch words = parse_link_search(" Iron  SWORD ");
    CHECK(words.by == By::Words);
    CHECK(words.words == (std::vector<std::string>{"iron", "sword"}));
    CHECK(parse_link_search("23029").by == By::Id);
    const LinkSearch item = parse_link_search(" [&AgGqtgDgfQ4AAP9fAAAnYAAA] ");
    CHECK(item.by == By::Link);
    CHECK_EQ(item.kind, int(chat::kItemLinks));
    CHECK_EQ(item.id, 46762u);
    CHECK_EQ(item.item.skin, 3709u);
    CHECK_EQ(item.item.upgrade2, 24615u);
    const LinkSearch coin = parse_link_search("[&AQAAAAA=]");
    CHECK(coin.by == By::OtherLink);
    CHECK_FALSE(coin.other.empty());
    CHECK(parse_link_search("[&zzz").other.empty());
}

CM_TEST(ui_chat_links, finds_by_name_id_and_link) {
    CHECK_EQ(found(""), std::string("100 101 102 500 501 300 200 800 400 600 700"));
    CHECK_EQ(found("sword"), std::string("100 102 300"));
    CHECK_EQ(found("sword iron"), std::string("100 300"));
    CHECK_EQ(found("\xC3\xA9TOILE"), std::string("400"));          // case, past plain letters
    CHECK_EQ(found("waypoint queensdale"), std::string("400"));     // by its kind and its map
    CHECK_EQ(found("200"), std::string("200 101"));                 // the id first, then the name with it
    CHECK_EQ(found(chat::encode_id(0x0A, 200), chat::kItemLinks, int(chat::LinkMark::Test)), std::string("200"));   // whatever is picked
    CHECK_EQ(found(chat::encode_id(0x0A, 201)), std::string());
    CHECK_EQ(found("[&AQAAAAA=]"), std::string());
    CHECK_EQ(found("nothing like it"), std::string());
}

CM_TEST(ui_chat_links, counts_follow_the_other_filters) {
    const auto n = links();
    LinkQuery q;
    LinkView v = view_links(*n, q);
    CHECK_EQ(v.all_kinds, size_t{11});
    CHECK_EQ(v.kinds[chat::kItemLinks], size_t{3});
    CHECK_EQ(v.marks[size_t(chat::LinkMark::Used)], size_t{3});    // items 100 and 101, the skin
    CHECK_EQ(v.marks[size_t(chat::LinkMark::Named)], size_t{2});   // the recipe and the map point
    CHECK_EQ(v.marks[size_t(chat::LinkMark::Test)], size_t{1});
    q.kind = chat::kItemLinks;
    q.mark = int(chat::LinkMark::Test);
    v = view_links(*n, q);
    CHECK_EQ(ids(*n, v), std::string("102"));
    CHECK_EQ(v.all_kinds, size_t{1});   // of this mark
    CHECK_EQ(v.all_marks, size_t{3});   // of this kind
    CHECK_EQ(v.marks[size_t(chat::LinkMark::Used)], size_t{2});
}

CM_TEST(ui_chat_links, orders_by_name_and_by_use) {
    const auto n = links();
    LinkQuery q;
    q.column = LinkColumn::Name;
    CHECK_EQ(ids(*n, view_links(*n, q)), std::string("200 100 300 101 102 400 500 501 800 600 700"));
    q.ascending = false;
    std::string down = ids(*n, view_links(*n, q));
    CHECK_EQ(down.substr(0, 23), std::string("400 102 101 300 100 200"));   // those without a name stay last
    q.column = LinkColumn::Users;
    CHECK_EQ(ids(*n, view_links(*n, q)).substr(0, 3), std::string("100"));
}

CM_TEST(ui_chat_links, says_what_items_and_skins_are) {
    chat::LinkRow r;
    CHECK_EQ(item_facts(r), std::string());
    r.what = 24, r.rarity = 5, r.level = 80;
    CHECK_EQ(item_facts(r), std::string("Exotic weapon, level 80"));
    r.what = 9, r.rarity = 1, r.level = 0;
    CHECK_EQ(item_facts(r), std::string("Basic gathering tool"));
    r.what = 6;
    CHECK_EQ(item_facts(r), std::string("Basic crafting material"));
    cmap::SkinFacts f;
    CHECK_EQ(skin_facts_text(f), std::string());
    f.type = cmap::SkinFacts::kArmor, f.part = 0, f.weight = 3;
    CHECK_EQ(skin_facts_text(f), std::string("Heavy coat"));
    f.type = cmap::SkinFacts::kWeapon, f.part = 6;
    CHECK_EQ(skin_facts_text(f), std::string("Greatsword"));
}

CM_TEST(ui_chat_links, the_window_lists_filters_and_shows_a_link) {
    App app;
    ChatLinkTool t(app.host());
    t.start();
    CHECK(t.busy());
    CHECK(settled(t));
    CHECK_EQ(t.status(), std::string("11 links"));
    const ChatLinkTool::Row first = t.row(0);
    CHECK_EQ(first.name, std::string("Iron Sword"));
    CHECK_EQ(first.about, std::string("Exotic weapon, level 80"));
    CHECK_EQ(first.link, chat::encode_id(0x02, 100));
    CHECK_EQ(first.users, std::string("2"));
    CHECK_EQ(t.row(3).about, std::string("Skill: fact"));   // among all kinds it says so

    t.pick_kind(chat::kMapPointLinks);
    CHECK(settled(t));
    CHECK_EQ(shown(t), std::string("400"));
    CHECK_EQ(t.row(0).about, std::string("Waypoint, Queensdale"));
    t.pick(0);
    CHECK(t.picked().can_map);
    CHECK_FALSE(t.picked().item);
    t.open_map();
    CHECK(app.opened_maps == std::vector<uint32_t>{15});

    t.pick_kind(-1);
    t.search("iron");
    CHECK(settled(t));
    CHECK_EQ(shown(t), std::string("100 300"));
    t.pick(0);
    const ChatLinkTool::Picked& p = t.picked();
    CHECK_EQ(p.title, std::string("Iron Sword"));
    CHECK_EQ(p.line, std::string("Item 100"));
    CHECK_FALSE(p.used_by.empty());
    CHECK(pump_until([&] { return p.state == ChatLinkTool::PictureState::Ready; }));
    t.open_picture();
    t.open_model();
    CHECK(app.files == (std::vector<uint32_t>{7, 9}));
    t.open_object();
    CHECK(app.objects.size() == 1 && app.objects[0] == (cschema::ContentObjectId{cschema::CONTENT_ROOT_FILE_ID, 0}));
}

CM_TEST(ui_chat_links, the_item_builder_takes_numbers_and_links) {
    App app;
    ChatLinkTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.pick(0);
    t.set_build({"5", "200", chat::encode_id(0x02, 101), ""});
    CHECK_EQ(t.picked().link, chat::encode_item({100, 5, 200, 101, 0}));
    CHECK_EQ(t.picked().parts, std::string("Skin: Dreamer\nUpgrade 1: Sigil of Fire 200"));
    CHECK(t.picked().wrong.empty());
    const auto wrong = [&](const ChatLinkTool::Build& b) {
        t.set_build(b);
        return t.picked().link.empty() && !t.picked().wrong.empty();
    };
    CHECK(wrong({"0", "", "", ""}));
    CHECK(wrong({"251", "", "", ""}));
    CHECK(wrong({"1", "201", "", ""}));                              // no such skin
    CHECK(wrong({"1", chat::encode_id(0x02, 101), "", ""}));         // not a skin
    CHECK(wrong({"1", "", "100", ""}));                              // a weapon is no upgrade
    t.set_build({});
    CHECK_EQ(t.picked().link, chat::encode_id(0x02, 100));
    t.set_build({"7", "", "", ""});
    t.pick(1);   // another item starts anew
    CHECK(t.build() == ChatLinkTool::Build{});

    // A pasted link picks its row and fills the builder.
    const std::string pasted = chat::encode_item({100, 9, 200, 101, 0});
    t.search(pasted);
    CHECK(settled(t));
    CHECK_EQ(t.picked().line, std::string("Item 100"));
    CHECK(t.picked().wiki.kind == WikiKind::Item);
    CHECK_EQ(t.picked().wiki.number, 100u);
    CHECK_EQ(t.picked().link, pasted);
    CHECK_EQ(t.build().quantity, std::string("9"));
    t.search("[&AQAAAAA=]");
    CHECK(settled(t));
    CHECK_EQ(t.row_count(), size_t{0});
    CHECK(t.picked().other);   // it has lines of its own
    CHECK_EQ(t.picked().title, chat::coin_words(0));
    CHECK(t.picked().wiki == WikiThing{});
}

CM_TEST(ui_chat_links, asks_for_the_names_of_the_rows_on_show) {
    App app;
    ChatLinkTool t(app.host());
    std::vector<size_t> changed;
    t.on_row = [&](size_t at) { changed.push_back(at); };
    t.start();
    CHECK(settled(t));
    t.pick_kind(chat::kTraitLinks);
    CHECK(settled(t));
    CHECK_EQ(t.row(0).about, std::string("fact"));
    CHECK_EQ(t.row(0).name, std::string());
    CHECK(pump_until([&] { return !app.wanted.empty(); }));
    CHECK_EQ(app.wanted.size(), size_t{1});
    app.trait = "Hard to Catch";
    CHECK(pump_until([&] { return !changed.empty(); }));
    CHECK_EQ(t.row(0).name, std::string("Hard to Catch"));
}

CM_TEST(ui_chat_links, reads_again_for_another_archive) {
    App app;
    app.open = false;
    ChatLinkTool t(app.host());
    t.start();
    CHECK_FALSE(t.busy());
    CHECK(t.empty_text().find("Open Gw2.dat") != std::string::npos);
    app.open = true;
    app.archive = 2;
    CHECK(pump_until([&] { return t.row_count() == 11; }));
    CHECK(settled(t));
}

// ---- links without a list, and the keys of a pasted item link

namespace {
struct FactsSource : ContentTreeSource {
    test::LinkFactsContent content;
    explicit FactsSource(uint32_t texts) : content{{texts}} {}
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 1; }
};

/// The app over test::LinkFactsContent, whose texts start at @p texts.
struct LockedApp : App {
    uint32_t texts;
    explicit LockedApp(uint32_t t) : texts(t) {}
    ChatLinkTool::Host host() {
        ChatLinkTool::Host h = App::host();
        h.source = [this]() -> std::unique_ptr<ContentTreeSource> { return std::make_unique<FactsSource>(texts); };
        h.names = [](const chat::LinkList& l, const std::atomic<bool>&) { return std::vector<std::string>(l.rows().size()); };
        h.name = [](uint32_t type, uint32_t id) -> std::optional<std::string> {
            if (type == 64) return id == 900 ? "Quick Shot" : "Long Shot";
            if (type == 9) return id == 2 ? "Black" : "Ocean";
            return std::string();
        };
        h.maps = [] { return std::unordered_map<uint32_t, std::string>{{38, "Eternal Battlegrounds"}}; };
        h.read_texts = [this](Gw2Dat*, const std::vector<chat::TextAsk>& asks) { return chat::read_texts(test::LinkTexts{texts}.source(), asks); };
        h.dye_rgb = [](uint32_t dye) { return dye == 2 ? std::optional<uint32_t>(0x101010) : std::nullopt; };
        h.all_names = [](uint32_t type) {
            return type == 9 ? std::vector<std::pair<uint32_t, std::string>>{{2, "Black"}, {7, "Ocean"}} : std::vector<std::pair<uint32_t, std::string>>{};
        };
        h.files = [](uint32_t type, uint32_t) { return type == 64 ? std::vector<uint32_t>{7} : std::vector<uint32_t>{}; };
        return h;
    }
};

ChatLinkTool::Part line(const ChatLinkTool& t, const std::string& label) {
    for (size_t i = 0; i < t.part_count(); ++i)
        if (t.part(i).label == label) return t.part(i);
    return {};
}
void pick_line(ChatLinkTool& t, const std::string& label) {
    for (size_t i = 0; i < t.part_count(); ++i)
        if (t.part(i).label == label) return t.pick_part(static_cast<int>(i));
    t.pick_part(-1);
}
} // namespace

CM_TEST(ui_chat_links, a_link_without_a_list_shows_its_lines) {
    LockedApp app(856);
    ChatLinkTool t(app.host());
    t.search("[&AdsnAAA=]");
    CHECK(t.picked().other);   // before anything is read
    CHECK_EQ(t.picked().title, std::string("1 gold 2 silver 3 copper"));
    t.start();
    CHECK(settled(t));
    CHECK_EQ(t.row_count(), size_t{0});
    CHECK_EQ(t.part_count(), size_t{1});

    t.search("[&DAYAAAAmAAAA]");
    CHECK(settled(t));
    CHECK(pump_until([&] { return !line(t, "Objective").value.starts_with("Objective "); }));   // its texts are read for it
    CHECK_EQ(line(t, "Objective").value, std::string("Hello, friend (Iron Plate)"));
    CHECK_EQ(line(t, "Map").value, std::string("Eternal Battlegrounds"));
    t.search("sword");
    CHECK(settled(t));
    CHECK_FALSE(t.picked().other);
    CHECK_EQ(t.part_count(), size_t{0});
    // A kind on the left goes from one link's lines back to the lists.
    t.search("[&AdsnAAA=]");
    CHECK(settled(t));
    t.pick_kind(-1);
    CHECK(settled(t));
    CHECK(t.typed().empty() && t.row_count() > 0);
}

CM_TEST(ui_chat_links, a_build_is_made_from_a_start) {
    LockedApp app(864);
    ChatLinkTool t(app.host());
    std::string box;
    t.on_change = [&](unsigned c) {
        if (c & ChatLinkTool::Typed) box = t.typed();
    };
    t.start();
    CHECK(settled(t));
    const auto starts = ChatLinkTool::starts();
    const auto build = std::ranges::find(starts, "Build");
    CHECK(build != starts.end());
    t.start_link(static_cast<size_t>(build - starts.begin()));
    CHECK_FALSE(box.empty());
    CHECK_EQ(t.edit().label, std::string("Profession"));
    t.change_all("ranger", "");
    CHECK_EQ(t.picked().title, std::string("Ranger build"));
    CHECK_EQ(box, t.picked().link);
    pick_line(t, "Utility 1");
    t.change_all("quick", "");
    CHECK(t.picked().wrong.empty());
    CHECK_EQ(line(t, "Utility 1").value, std::string("Quick Shot"));
    CHECK_EQ(chat::decode(t.picked().link).build->skills[2], uint16_t{77});
    CHECK_EQ(t.edit().label, std::string("Utility 1"));   // it stays picked
    const std::string before = t.picked().link;
    t.change_all("no such skill", "");
    CHECK_FALSE(t.picked().wrong.empty());
    CHECK_EQ(t.picked().link, before);
    // Its picture.
    const auto at = static_cast<size_t>(t.picked_part());
    CHECK(pump_until([&] {
        const ChatLinkTool::Icon* icon = t.part_icon(at, 33);
        return icon && !icon->rgba.empty();
    }));
    CHECK(t.part(at).key != 0);
    CHECK_EQ(app.icon_side.load(), 33);   // as large as it is drawn
}

CM_TEST(ui_chat_links, a_template_line_has_dyes_and_can_be_hidden) {
    LockedApp app(872);
    ChatLinkTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.search(chat::link_starts()[4].link);
    CHECK(settled(t));
    pick_line(t, "Chest");
    CHECK(t.edit().dyes);
    t.change_all("", "black, , ocean");
    CHECK_EQ(line(t, "Chest").dyes.size(), size_t{2});
    CHECK(line(t, "Chest").dyes[0].rgb == std::optional<uint32_t>(0x101010));
    CHECK_FALSE(line(t, "Chest").dyes[1].rgb.has_value());
    CHECK_EQ(t.edit().dye_names, std::string("Black, none, Ocean"));
    CHECK(t.edit().can_hide && t.edit().shown);
    t.show_part(false);
    CHECK_FALSE(t.edit().shown);
    CHECK_EQ(chat::decode(t.picked().link).look->shown, uint16_t{0x7ffb});
}

CM_TEST(ui_chat_links, a_wardrobe_template_goes_on_a_character) {
    LockedApp app(872);
    ChatLinkTool::Host h = app.host();
    std::optional<chat::LookLink> asked;
    h.open_look = [&](const chat::LookLink& l) { asked = l; };
    ChatLinkTool t(std::move(h));
    t.start();
    CHECK(settled(t));
    chat::LookLink l;
    l.slots.resize(chat::look_slots(chat::kWardrobeLink).size());
    l.shown = 0x7fff;
    t.search(chat::encode_look(l));   // an empty one
    CHECK(settled(t));
    CHECK_FALSE(t.picked().can_look);
    l.slots[2] = {809, {25, 7, 1, 1}};
    l.shown = 0x7ffe;
    t.search(chat::encode_look(l));
    CHECK(settled(t));
    CHECK(t.picked().can_look);
    t.open_look();
    CHECK(asked == l);
    asked.reset();
    t.search("[&AdsnAAA=]");
    CHECK(settled(t));
    CHECK_FALSE(t.picked().can_look);
    t.open_look();
    CHECK_FALSE(asked.has_value());
}

CM_TEST(ui_chat_links, a_pasted_item_link_opens_its_own_names) {
    LockedApp app(880);
    ChatLinkTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.search(test::LinkFactsContent::item_link(1));   // a wrong key for the name
    CHECK(settled(t));
    CHECK(pump_until([&] { return t.picked().notes.find("does not fit") != std::string::npos; }));
    CHECK_EQ(t.picked().title.find("Old Lamp"), std::string::npos);
    CHECK(t.picked().notes.find("of the Lantern") != std::string::npos);
    t.search(test::LinkFactsContent::item_link());
    CHECK(settled(t));
    CHECK(pump_until([&] { return t.picked().title == "Old Lamp"; }));
    CHECK_EQ(t.picked().parts, std::string("Upgrade 1: Quiet Gem"));
    CHECK_EQ(t.picked().link, chat::encode_item({100, 1, 0, 101, 0}));   // without the keys
    t.search("");
    CHECK(settled(t));
    t.search("100");
    CHECK(settled(t));
    CHECK_EQ(t.row(0).name, std::string("Old Lamp"));   // for as long as the program runs
}

CM_TEST(ui_chat_links, a_star_brings_its_link_back) {
    App app;
    ChatLinkTool t(app.host());
    t.show_favorite("item", 100);   // asked for before the list is there
    t.start();
    CHECK(settled(t));
    CHECK_EQ(t.picked().title, std::string("Iron Sword"));
    const auto sword = t.picked_thing();
    CHECK(sword && sword->kind == "item" && sword->id == 100 && sword->picture == 7);
    t.pick_kind(chat::kMapPointLinks);
    CHECK(settled(t));
    t.pick(0);
    const auto point = t.picked_thing();
    CHECK(point && point->kind == "map-point" && point->id == 400);
    t.show_favorite(sword->kind, sword->id);   // the kind picked leaves it out
    CHECK(settled(t));
    CHECK_EQ(t.picked().title, std::string("Iron Sword"));
    CHECK(t.picked_row() >= 0);
    CHECK_EQ(t.row_count(), size_t(11));
    t.show_favorite("trait", 4321);
    CHECK_EQ(t.status(), std::string("Trait 4321 is not in your game files any more."));
}
