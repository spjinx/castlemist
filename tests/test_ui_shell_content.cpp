/// @file
/// @brief The Game Content viewer's lists, field rows, links and history
///        (castlemist/ui/shell_content.h) on packs made here. No Slint, no archive.

#include "test_framework.h"

#include "castlemist/ui/shell_content.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace sh = castlemist::ui::shell;
namespace cntc = castlemist::cntc;
using Kind = sh::ContentFieldRow::Kind;
using Target = sh::ContentTarget::State;

namespace {

void put(cntc::Pack& p, uint32_t at, uint32_t v) {
    if (p.content.size() < at + 4) p.content.resize(at + 4);
    std::memcpy(p.content.data() + at, &v, 4);
}

cntc::Object& add(cntc::Pack& p, uint32_t type, uint32_t size, uint32_t uid, uint32_t data_id) {
    cntc::Object o;
    o.type = type;
    o.begin = p.objects.empty() ? 0 : p.objects.back().end;
    o.end = o.begin + size;
    o.data_id = data_id;
    p.content.resize(o.end);
    put(p, o.begin + 16, type);
    put(p, o.begin + 20, uid);
    if (data_id) put(p, o.begin + 40, data_id);
    p.objects.push_back(std::move(o));
    return p.objects.back();
}

/// Pack 0: an item (icon, a link to the skin in pack 1), a map with its name, a thing of
/// no known type. Pack 1: a skin with a model and a slot whose file is not set.
sh::ContentDb sample() {
    cntc::Pack a, b;
    a.base_id = 100;
    a.file_id = 1282830;
    a.file_refs = {0, 0, 1200313, 1200325};   // index 1: not set
    b.base_id = 200;
    b.file_id = 1282831;

    cntc::Object& item = add(a, 35, 200, 7, 76158);
    put(a, item.begin + 44, 24);
    put(a, item.begin + 96, 7);
    put(a, item.begin + 116, 80);
    put(a, item.begin + 120, 0x3F000000);   // 0.5, nothing known about it
    put(a, item.begin + 64, 3);             // the slot itself: an index, not a file id
    item.files = {{64, 3}};
    item.strings = {{24, "vl8Av.4gynM"}};
    item.code_name = "vl8Av.4gynM";
    cntc::Ref skin;
    skin.field = 176;
    skin.external = true;
    skin.target_file_index = 1;
    skin.target_offset = 0;
    item.refs = {skin};

    cntc::Object& map = add(a, 45, 200, 9, 50);
    map.strings = {{24, "ab1Cd.xyzAB"}, {176, "Lion's Arch"}};
    map.code_name = "ab1Cd.xyzAB";
    cntc::Object& odd = add(a, 301, 64, 5, 0);
    cntc::Ref own;   // to a place inside itself
    own.field = 24;
    own.target_offset = odd.begin + 48;
    cntc::Ref lost;  // a pack there is not
    lost.field = 32;
    lost.external = true;
    lost.target_file_index = 9;
    odd.refs = {own, lost};

    cntc::Object& s = add(b, 66, 128, 3, 6506);
    s.files = {{48, 2}, {88, 1}};

    sh::ContentDb db;
    db.packs = {std::make_shared<const cntc::Pack>(std::move(a)), std::make_shared<const cntc::Pack>(std::move(b))};
    db.states = {sh::ContentDb::State::Read, sh::ContentDb::State::Read};
    db.anchor = 0;
    db.complete = db.all_listed = true;
    return db;
}

std::optional<std::string> names(uint32_t type, uint32_t id) {
    if (type == 66 && id == 6506) return "Astralaria";
    if (type == 35) return std::nullopt;   // not looked up yet
    return "";
}

const sh::ContentFieldRow* row(const std::vector<sh::ContentFieldRow>& rows, const std::string& label) {
    for (const auto& r : rows)
        if (r.label == label) return &r;
    return nullptr;
}

sh::ContentKey key_of(const sh::ContentDb& db, int pack, size_t i) {
    return {pack, db.packs[static_cast<size_t>(pack)]->objects[i].begin};
}

} // namespace

CM_TEST(shell_content, types_have_honest_names_and_counts) {
    const sh::ContentDb db = sample();
    const auto all = sh::content_type_rows(db, -1);
    CHECK_EQ(all.size(), size_t(5));
    CHECK_EQ(all[0].name.text, std::string("All types"));
    CHECK_EQ(all[0].count, size_t(4));
    CHECK_EQ(all[1].name.text, std::string("Item"));
    CHECK_EQ(all[2].name.text, std::string("Map"));
    CHECK_EQ(all[3].name.text, std::string("Skin"));
    // No name is made up: the number, after the named ones.
    CHECK_EQ(all[4].name.text, std::string("Type 301"));
    CHECK_FALSE(all[4].name.known);
    CHECK_EQ(sh::content_type_rows(db, 1).size(), size_t(2));   // one file: only its types
    CHECK(sh::content_type_label(66).proven);
    CHECK(sh::content_type_label(1).proven);
    CHECK(sh::content_type_label(27).proven);
    CHECK(sh::content_type_label(12).proven);
    CHECK(sh::content_type_label(109).known);
    CHECK_FALSE(sh::content_type_label(109).proven);
}

CM_TEST(shell_content, titles_use_the_best_name_there_is) {
    const sh::ContentDb db = sample();
    using From = sh::ContentTitle::From;
    const auto skin = sh::content_title(db, key_of(db, 1, 0), names);
    CHECK_EQ(skin.text, std::string("Astralaria"));
    CHECK(skin.from == From::Game);
    const auto item = sh::content_title(db, key_of(db, 0, 0), names);
    CHECK_EQ(item.text, std::string("vl8Av.4gynM"));
    CHECK(item.from == From::Code);
    CHECK(item.pending);
    const auto map = sh::content_title(db, key_of(db, 0, 1), names);
    CHECK_EQ(map.text, std::string("Lion's Arch"));
    CHECK(map.from == From::Map);
    const auto odd = sh::content_title(db, key_of(db, 0, 2), names);
    CHECK_EQ(odd.text, std::string("Type 301 #5"));
    CHECK(odd.from == From::Id);
}

CM_TEST(shell_content, search_finds_names_text_and_ids) {
    const sh::ContentDb db = sample();
    const auto find = [&](const char* text, int type = -1, int pack = -1) {
        sh::ContentQuery q;
        q.text = text;
        q.type = type;
        q.pack = pack;
        return sh::content_objects(db, q, names);
    };
    CHECK_EQ(find("").size(), size_t(4));
    CHECK_EQ(find("", 35).size(), size_t(1));
    CHECK_EQ(find("", 66, 0).size(), size_t(0));
    CHECK(find(" ASTRAL ") == std::vector<sh::ContentKey>{key_of(db, 1, 0)});
    CHECK(find("lion's") == std::vector<sh::ContentKey>{key_of(db, 0, 1)});
    CHECK(find("76158") == std::vector<sh::ContentKey>{key_of(db, 0, 0)});
    CHECK_EQ(find("nothing like it").size(), size_t(0));
    // The exact number comes before the ones that only hold it: 5 is the odd one's id.
    const auto five = find("5");
    CHECK(five.size() == 4 && five[0] == key_of(db, 0, 2));
    // By name: real names first, A to Z.
    sh::ContentQuery q;
    q.by_name = true;
    const auto named = sh::content_objects(db, q, names);
    CHECK(named.size() == 4 && named[0] == key_of(db, 1, 0) && named[1] == key_of(db, 0, 1));
    // A stopped list gives nothing half done.
    CHECK(sh::content_objects(db, {}, names, [] { return true; }).empty());
}

CM_TEST(shell_content, item_rows_say_what_each_value_means) {
    const sh::ContentDb db = sample();
    const auto rows = sh::content_field_rows(db, key_of(db, 0, 0));
    const auto* type = row(rows, "Item type");
    CHECK(type && type->value == "Weapon (24)");
    const auto* rarity = row(rows, "Rarity");
    CHECK(rarity && rarity->value == "Legendary (7)");
    CHECK(row(rows, "Level") && row(rows, "Level")->value == "80");
    CHECK(row(rows, "API ID") && row(rows, "API ID")->value == "76158");
    // The slot holds an index into the shared table; the row shows the file.
    const auto* icon = row(rows, "Icon");
    CHECK(icon && icon->kind == Kind::File && icon->file_id == 1200325 && icon->link);
    const auto* skin = row(rows, "Skin");
    CHECK(skin && skin->kind == Kind::Object && skin->link && skin->target == key_of(db, 1, 0));
    // What nobody knows is there, marked as such, with no meaning made up.
    const auto* odd = row(rows, "+120");
    CHECK(odd && odd->kind == Kind::Unknown && odd->note == "As a decimal number: 0.5");
    // ... once: a value shown above is not in the unknown part again.
    CHECK(row(rows, "+44") == nullptr);
    CHECK(row(rows, "+64") == nullptr);
    // Unknown rows come last.
    bool unknown = false;
    for (const auto& r : rows) {
        if (r.kind == Kind::Unknown) unknown = true;
        else CHECK_FALSE(unknown);
    }
}

CM_TEST(shell_content, texts_come_in_after_the_rows) {
    sh::ContentDb db = sample();
    cntc::Pack a = *db.packs[0];
    put(a, 132, 4711);   // the item's description
    db.packs[0] = std::make_shared<const cntc::Pack>(std::move(a));
    auto rows = sh::content_field_rows(db, key_of(db, 0, 0));
    const auto at = [&] { return row(rows, "Description"); };
    CHECK(at() && at()->text == 4711 && at()->value == "…");
    CHECK(sh::put_content_texts(rows, {}) == std::vector<uint32_t>{4711});
    CHECK(at()->value == "…");
    auto locked = rows, none = rows;
    CHECK(sh::put_content_texts(rows, {{4711, {"A sharp thing.", false}}}).empty());
    CHECK_EQ(at()->value, std::string("A sharp thing."));
    CHECK(sh::put_content_texts(locked, {{4711, {"", true}}}).empty());
    CHECK(row(locked, "Description")->value == "Locked" && !row(locked, "Description")->note.empty());
    CHECK(sh::put_content_texts(none, {{4711, {}}}).empty());
    CHECK_EQ(row(none, "Description")->value, std::string("None"));
}

CM_TEST(shell_content, a_link_is_a_skin_only_when_it_leads_to_one) {
    sh::ContentDb db = sample();
    cntc::Pack b = *db.packs[1];
    b.objects[0].type = 45;
    db.packs[1] = std::make_shared<const cntc::Pack>(std::move(b));
    const auto rows = sh::content_field_rows(db, key_of(db, 0, 0));
    CHECK(row(rows, "Skin") == nullptr);
    CHECK(row(rows, "Field +176") && row(rows, "Field +176")->link);
    db.states[1] = sh::ContentDb::State::Waiting;
    const auto waiting = sh::content_field_rows(db, key_of(db, 0, 0));
    CHECK(row(waiting, "Skin") && !row(waiting, "Skin")->proven);
}

CM_TEST(shell_content, a_guid_place_past_the_object_is_not_read) {
    sh::ContentDb db = sample();
    db.types.resize(36);
    for (const uint32_t at : {0xFFFFFFF0u, 0xFFFFFFFEu, 185u}) {
        db.types[35].guid_offset = at;
        CHECK(row(sh::content_field_rows(db, key_of(db, 0, 0)), "GUID") == nullptr);
    }
    db.types[35].guid_offset = 184u;
    const auto rows = sh::content_field_rows(db, key_of(db, 0, 0));
    CHECK(row(rows, "GUID") != nullptr);
}

CM_TEST(shell_content, unknown_rows_cover_every_byte_and_are_capped) {
    const sh::ContentDb db = sample();
    const sh::ContentKey k = key_of(db, 0, 2);
    const auto rows = sh::content_field_rows(db, k);
    // +24 points inside the object: layout, not a link to follow.
    const auto* own = row(rows, "+24");
    CHECK(own && own->kind == Kind::Unknown && !own->link && own->value == "Points to +48");
    const auto* lost = row(rows, "Field +32");
    CHECK(lost && !lost->link && lost->value == "Not found");
    const auto* zeros = row(rows, "+40 to +60");
    CHECK(zeros && zeros->value == "0");
    const auto cut = sh::content_field_rows(db, k, 0);
    CHECK(!cut.empty() && cut.back().kind == Kind::Unknown && cut.back().value.find("more values") != std::string::npos);
}

CM_TEST(shell_content, files_and_links_wait_for_what_is_not_read_yet) {
    sh::ContentDb db = sample();
    const auto unset = sh::content_field_rows(db, key_of(db, 1, 0));
    CHECK(row(unset, "Model") && row(unset, "Model")->file_id == 1200313);
    CHECK(row(unset, "Icon") && !row(unset, "Icon")->link && row(unset, "Icon")->value == "None");

    const cntc::Ref ref = db.packs[0]->objects[0].refs[0];
    CHECK(sh::content_target(db, key_of(db, 0, 0), ref).state == Target::Object);
    db.states[1] = sh::ContentDb::State::Waiting;
    CHECK(sh::content_target(db, key_of(db, 0, 0), ref).state == Target::Waiting);
    // Without the full list of packs, the pack number means nothing.
    db.all_listed = false;
    CHECK(sh::content_target(db, key_of(db, 0, 0), ref).state == Target::Missing);
    // Without the file table no file is shown: never the raw index as a file id.
    db.anchor = static_cast<size_t>(-1);
    const auto rows = sh::content_field_rows(db, key_of(db, 0, 0));
    CHECK(row(rows, "Icon") && !row(rows, "Icon")->link && row(rows, "Icon")->file_id == 0);
}

CM_TEST(shell_content, back_returns_to_the_same_place) {
    sh::ContentHistory h;
    CHECK_FALSE(h.enter(0, 100));
    sh::ContentPlace here;
    here.query.type = 35;
    here.query.text = "bow";
    here.object = {0, 400};
    here.type_y = -28;
    here.list_y = -4200;
    here.field_y = -84;
    here.field = 6;
    here.step = 2;
    h.place() = here;
    CHECK_FALSE(h.can_step(-1));

    // A followed link is a step of its own.
    sh::ContentPlace skin;
    skin.query.type = 66;
    skin.object = {1, 0};
    h.follow(skin);
    CHECK(h.can_step(-1));
    CHECK_FALSE(h.can_step(1));
    CHECK(h.step(-1));
    CHECK(h.place() == here);
    CHECK(h.step(1));
    CHECK(h.place() == skin);

    // A file link: the window's history goes one on, and Back enters step 0 again.
    h.cut(1);
    h.leave();
    CHECK_FALSE(h.can_step(-1));   // the file's own viewer is on show
    CHECK(h.enter(0, 100));
    CHECK(h.place() == skin);
    CHECK(h.step(-1));
    CHECK(h.place() == here);

    // Opening something else from the first place drops the links after it.
    h.cut(1);
    CHECK_FALSE(h.can_step(1));
    // Another entry at the same step is a new visit.
    CHECK_FALSE(h.enter(0, 200));
    CHECK(h.place() == sh::ContentPlace{});
    h.cut(0);
    CHECK_FALSE(h.enter(0, 200));
}

namespace {

struct BrokenSource final : sh::ContentSource {
    BrokenSource() {
        slots = {{100, 1282830}, {200, 1282831}};
        all_listed = true;
    }
    std::vector<uint8_t> read(size_t) override { return {1, 2, 3}; }
};

struct Loop {
    std::deque<std::function<void()>> q;
    std::mutex m;
    void run() {
        for (;;) {
            std::function<void()> f;
            {
                std::lock_guard<std::mutex> l(m);
                if (q.empty()) return;
                f = std::move(q.front());
                q.pop_front();
            }
            f();
        }
    }
};

} // namespace

CM_TEST(shell_content, session_says_when_nothing_reads_and_drops_late_results) {
    Loop loop;
    int changes = 0;
    sh::ContentSession::Env env;
    env.post = [&](std::function<void()> f) {
        std::lock_guard<std::mutex> l(loop.m);
        loop.q.push_back(std::move(f));
    };
    env.changed = [&] { ++changes; };
    {
        sh::ContentSession none(env);
        none.load(nullptr, 0);
        CHECK_FALSE(none.state().error.empty());
        CHECK_FALSE(none.started());
    }
    sh::ContentSession s(env);
    s.load(std::make_unique<BrokenSource>(), 200);
    s.drain();
    loop.run();
    CHECK(s.state().db && s.state().db->complete);
    CHECK_FALSE(s.state().error.empty());
    CHECK(s.state().progress.empty());
    CHECK(s.state().db->states[0] == sh::ContentDb::State::Failed);
    // Only the last list asked for lands.
    sh::ContentQuery q;
    s.list(q);
    q.type = 35;
    s.list(q);
    CHECK(s.state().listing);
    s.drain();
    loop.run();
    CHECK_FALSE(s.state().listing);
    CHECK_EQ(s.state().list_serial, uint64_t(1));
    // Nothing lands after cancel().
    s.list(q);
    s.drain();
    s.cancel();
    changes = 0;
    loop.run();
    CHECK_EQ(changes, 0);
}
