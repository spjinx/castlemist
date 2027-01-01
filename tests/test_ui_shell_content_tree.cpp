/// @file
/// @brief Tests for the object tree (shell_content_tree.h): filters, counts, rows, keys,
/// detail and the session. Synthetic packs only.

#include "content_pack_fixture.h"
#include "test_framework.h"

#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_viewers.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace sh = castlemist::ui::shell;
using castlemist::test::code_text;
using castlemist::test::SmallContent;
using sh::TreeKey;
using sh::TreeRow;
using sh::TreeShow;

namespace {

using Store = std::shared_ptr<const sh::ContentObjectStore>;

const Store& store() {
    static const Store s = SmallContent().load().store;
    if (!s) castlemist::test::fail(__FILE__, __LINE__, "the synthetic content did not load");
    return s;
}

sh::TreeFilter filter(std::string type, std::string name = {}, TreeShow show = TreeShow::All, std::vector<uint32_t> files = {}) {
    sh::TreeFilter f;
    f.type = std::move(type);
    f.name = std::move(name);
    f.show = show;
    f.files = std::move(files);
    return f;
}

std::shared_ptr<const sh::TreeView> view(const sh::TreeFilter& f = {}) { return sh::filter_content_tree(*store(), f); }

/// The rows as text: two spaces a level, "+" closed, "-" open, a folder's count behind it.
std::string text(const sh::ContentTreeRows& rows) {
    std::string out;
    for (const TreeRow& r : rows.rows()) {
        const auto t = sh::content_tree_row_text(*rows.store(), *rows.view(), r);
        out += std::string(r.depth * 2u, ' ') + (!rows.can_open(r) ? "" : rows.is_open(r) ? "-" : "+") +
               (t.type.empty() ? "" : t.type + " ") + t.name + (t.count.empty() ? "" : " " + t.count) + (t.dim ? " (dim)" : "") + "\n";
    }
    return out;
}

std::string shown(const sh::TreeFilter& f) {
    sh::ContentTreeRows rows;
    rows.show(store(), view(f));
    return text(rows);
}

} // namespace

CM_TEST(shell_content_tree, folders_hold_counts_and_open_one_by_one) {
    sh::ContentTreeRows rows;
    rows.show(store(), view());
    // The top folder is open at first; Empty has nothing in it and no row.
    CHECK_EQ(text(rows), std::string("-Gw2 7\n  +Skills 2\n  +World 5\n+(no folder) 1\n"));
    rows.toggle(2);
    CHECK_EQ(text(rows), std::string("-Gw2 7\n  +Skills 2\n  -World 5\n    +Tyria 2\n    +~Zz9+/ 3\n+(no folder) 1\n"));
    rows.toggle(3);
    CHECK_EQ(text(rows), std::string("-Gw2 7\n  +Skills 2\n  -World 5\n    -Tyria 2\n      Type 87 Cave 9\n"
                                     "      +Type 87 Cave 10\n    +~Zz9+/ 3\n+(no folder) 1\n"));
    rows.toggle(5);  // the object's part comes under it
    CHECK(text(rows).find("      -Type 87 Cave 10\n        Skill #3\n") != std::string::npos);
    rows.toggle(0);
    CHECK_EQ(text(rows), std::string("+Gw2 7\n+(no folder) 1\n"));
    rows.toggle(0);  // what was open inside still is
    CHECK(text(rows).find("Cave 9") != std::string::npos);
    rows.toggle(999);  // no such row
    CHECK_EQ(sh::content_tree_summary(*store(), *rows.view()), std::string("9 objects \xC2\xB7 1 of them parts of another"));
}

CM_TEST(shell_content_tree, a_blank_name_says_so) {
    const auto v = view();
    const auto blank = sh::content_tree_row_text(*store(), *v, {7, 0, TreeRow::Object});
    CHECK_EQ(blank.type, std::string("Type 88"));
    CHECK_EQ(blank.name, std::string("no name"));
    CHECK_FALSE(blank.proven);
    CHECK_FALSE(sh::content_tree_row_text(*store(), *v, {4, 0, TreeRow::Object}).proven);
    CHECK(sh::content_tree_row_text(*store(), *v, {3, 0, TreeRow::Object}).proven);
}

CM_TEST(shell_content_tree, both_filters_work_together_and_keep_the_folders) {
    // The part of a hit stays under it, closed.
    CHECK_EQ(shown(filter("", "cave")),
             std::string("-Gw2 2\n  -World 2\n    -Tyria 2\n      Type 87 Cave 9\n      +Type 87 Cave 10\n"));
    // A type by part of its name in any case. A part that passes keeps its object, dim.
    CHECK_EQ(shown(filter(" SKIL ")),
             "-Gw2 4\n  -Skills 2\n    Skill Fireball\n    Skill ~" + code_text(u"Secret") +
                 "\n  -World 2\n    -Tyria 1\n      -Type 87 Cave 10 (dim)\n        Skill #3\n    -~Zz9+/ 1\n      Skill ~" +
                 code_text(u"Hidden") + "\n-(no folder) 1\n  Skill #9\n");
    CHECK_EQ(shown(filter("skill", "FIRE")), std::string("-Gw2 1\n  -Skills 1\n    Skill Fireball\n"));
    CHECK_EQ(shown(filter("87", "9")), std::string("-Gw2 1\n  -World 1\n    -Tyria 1\n      Type 87 Cave 9\n"));
    CHECK_EQ(view(filter("type 87"))->hits, 2u);
    CHECK_EQ(view(filter("type 10"))->hits, 0u);  // the number is the whole number
    // By code, and never across two names.
    CHECK_EQ(view(filter("", code_text(u"Secret")))->hits, 1u);
    CHECK_EQ(view(filter("", "10\ncave"))->hits, 0u);

    const auto none = view(filter("87", "fire"));
    CHECK_EQ(none->hits, 0u);
    CHECK_EQ(shown(filter("87", "fire")), std::string());
    CHECK_EQ(sh::content_tree_empty_note(*none), std::string("Nothing matches."));
    CHECK_EQ(sh::content_tree_empty_note(*view(filter("banana"))).find("No type is called"), 0u);
    CHECK(sh::content_tree_empty_note(*view()).empty());
    CHECK_EQ(sh::content_tree_summary(*store(), *view(filter("87"))), std::string("2 of 9 objects"));
    CHECK(sh::filter_content_tree(*store(), {}, [] { return true; }) == nullptr);
}

CM_TEST(shell_content_tree, a_folder_is_found_by_its_name) {
    // All that is in it comes along, folders below it too.
    CHECK_EQ(shown(filter("", " TYRIA ")),
             std::string("-Gw2 2\n  -World 2\n    -Tyria 2\n      Type 87 Cave 9\n      +Type 87 Cave 10\n"));
    CHECK_EQ(view(filter("", "world"))->shown, 5u);
    CHECK_EQ(view(filter("", "zz9+"))->shown, 3u);           // a folder's code
    CHECK_EQ(view(filter("87", "world"))->hits, 2u);        // the type still counts
    CHECK_EQ(view(filter("", "empty"))->shown, 0u);
    CHECK_EQ(view(filter("", "world.tyria"))->shown, 0u);    // one folder's name, not the path
}

CM_TEST(shell_content_tree, the_word_type_is_not_a_name) {
    sh::TreeFilter f;
    f.type = "ty";   // "Type 87" is a stand-in, not what the type is called
    CHECK_EQ(view(f)->types, size_t(0));
    f.type = "type 87";
    CHECK_EQ(view(f)->types, size_t(1));
    f.type = "skil";
    CHECK_EQ(view(f)->types, size_t(1));
}

CM_TEST(shell_content_tree, code_only_folders_and_names_can_be_hidden) {
    // Known folders: the ones with a code in their path go, and "(no folder)".
    const auto folders = view(filter("", "", TreeShow::NamedFolders));
    CHECK_EQ(folders->hits, 5u);
    CHECK_EQ(folders->folder_count[3], 0u);
    CHECK_EQ(folders->folder_count[6], 0u);
    // Known names: a part without a name is left out too.
    CHECK_EQ(shown(filter("", "a", TreeShow::NamedObjects)),
             std::string("-Gw2 4\n  -Skills 1\n    Skill Fireball\n  -World 3\n    -Tyria 2\n      Type 87 Cave 9\n"
                         "      Type 87 Cave 10\n    -~Zz9+/ 1\n      Map Harbor\n"));
}

CM_TEST(shell_content_tree, a_file_finds_the_objects_that_use_it) {
    CHECK_EQ(shown(filter("", "", TreeShow::All, {300})),
             std::string("-Gw2 2\n  -Skills 1\n    Skill Fireball\n  -World 1\n    -Tyria 1\n      -Type 87 Cave 10 (dim)\n"
                         "        Skill #3\n"));
    CHECK_EQ(view(filter("skill", "fire", TreeShow::All, {300}))->hits, 1u);
    CHECK_EQ(sh::content_tree_empty_note(*view(filter("", "", TreeShow::All, {12}))), std::string("No object uses this file."));
}

CM_TEST(shell_content_tree, clearing_a_filter_gives_back_what_was_open) {
    sh::ContentTreeRows rows;
    rows.show(store(), view());
    rows.toggle(1);  // Skills
    const std::string before = text(rows);
    rows.show(store(), view(filter("map")));
    CHECK(text(rows).find("Map Harbor") != std::string::npos);
    rows.toggle(0);  // closing while filtered does not touch the browse state
    CHECK_EQ(text(rows), std::string("+Gw2 1\n"));
    rows.show(store(), view());
    CHECK_EQ(text(rows), before);
    // The object picked in the filter is shown: its folders open.
    const int at = rows.reveal(TreeRow::Object, 6);
    CHECK(at > 0);
    if (at > 0) CHECK(rows.rows()[static_cast<size_t>(at)] == (TreeRow{6, 3, TreeRow::Object}));
    // A part opens its object; a second time nothing closes.
    const int part = rows.reveal(TreeRow::Object, 2);
    CHECK(part > 0);
    if (part > 0) CHECK(rows.rows()[static_cast<size_t>(part)].kind == TreeRow::Part);
    CHECK_EQ(rows.reveal(TreeRow::Part, 2), part);
    CHECK_EQ(rows.reveal(TreeRow::Folder, 5), -1);  // Empty has no row
    CHECK_EQ(rows.reveal(TreeRow::Object, 1000), -1);
    rows.show(store(), view(filter("map")));
    CHECK_EQ(rows.reveal(TreeRow::Object, 3), -1);  // the filter leaves it out
    rows.clear();
    CHECK(rows.rows().empty());
    CHECK(rows.store() == nullptr);
}

CM_TEST(shell_content_tree, the_arrow_keys_open_close_and_walk) {
    sh::ContentTreeRows rows;
    CHECK_EQ(rows.key(TreeKey::Down, -1, 10), -1);
    rows.show(store(), view());
    CHECK_EQ(rows.key(TreeKey::Down, -1, 10), 0);
    CHECK_EQ(rows.key(TreeKey::Down, 0, 10), 1);
    CHECK_EQ(rows.key(TreeKey::Up, 0, 10), 0);
    CHECK_EQ(rows.key(TreeKey::End, 0, 10), 3);
    CHECK_EQ(rows.key(TreeKey::Home, 3, 10), 0);
    CHECK_EQ(rows.key(TreeKey::PageDown, 0, 2), 2);
    CHECK_EQ(rows.key(TreeKey::PageUp, 3, 10), 0);
    CHECK_EQ(rows.key(TreeKey::Right, 2, 10), 2);  // opens World
    CHECK_EQ(rows.rows().size(), 6u);
    CHECK_EQ(rows.key(TreeKey::Right, 2, 10), 3);  // goes in
    CHECK_EQ(rows.key(TreeKey::Left, 3, 10), 2);   // closed: goes out
    CHECK_EQ(rows.key(TreeKey::Left, 2, 10), 2);   // closes
    CHECK_EQ(rows.rows().size(), 4u);
    CHECK_EQ(rows.key(TreeKey::Left, 2, 10), 0);
}

CM_TEST(shell_content_tree, the_detail_tells_a_known_name_from_a_code) {
    const auto value = [](const sh::TreeDetail& d, const std::string& label) {
        for (const auto& f : d.fields)
            if (f.label == label) return f.value;
        return std::string("-");
    };
    const auto names = [](uint32_t type, uint32_t id) { return type == 64 && id == 5501 ? std::string("Fire Ball") : std::string(); };
    auto d = sh::content_tree_detail(*store(), {3, 0, TreeRow::Object}, names);
    CHECK_EQ(d.type, std::string("Skill"));
    CHECK_EQ(d.name, std::string("Fireball"));
    CHECK(d.proven);
    CHECK_EQ(value(d, "Type"), std::string("Skill (type 64)"));
    CHECK_EQ(value(d, "Folder"), std::string("Gw2 > Skills"));
    CHECK(value(d, "Name").find("known") != std::string::npos);
    CHECK_EQ(value(d, "Shown in game as"), std::string("Fire Ball"));
    CHECK_EQ(value(d, "Game id"), std::string("5501"));
    CHECK_EQ(value(d, "Object id"), std::string("1282830:0xd8"));  // the fourth object: 3 * 72
    CHECK_EQ(value(d, "Pack"), std::string("File 1282830"));
    CHECK_EQ(d.files.size(), 1u);

    d = sh::content_tree_detail(*store(), {4, 0, TreeRow::Object});
    CHECK_FALSE(d.proven);
    CHECK_EQ(d.name, "~" + code_text(u"Secret"));
    CHECK_EQ(value(d, "Name").find("Not known"), 0u);

    // An object lists its parts' files after its own, each once, and says whose they are.
    d = sh::content_tree_detail(*store(), {0, 0, TreeRow::Object});
    CHECK_EQ(value(d, "Parts"), std::string("1"));
    CHECK_EQ(d.files.size(), 3u);
    if (d.files.size() == 3) {
        CHECK(d.files[1].note.empty());
        CHECK_EQ(d.files[2].file_id, 300u);
        CHECK_EQ(d.files[2].note, std::string("in its part Skill #3"));
    }
    d = sh::content_tree_detail(*store(), {2, 0, TreeRow::Part});
    CHECK_EQ(value(d, "Part of"), std::string("Type 87 Cave 10"));
    d = sh::content_tree_detail(*store(), {7, 0, TreeRow::Object});
    CHECK_EQ(value(d, "Name"), std::string("The game stores no name for it."));
    d = sh::content_tree_detail(*store(), {1, 0, TreeRow::Folder});
    CHECK_EQ(d.type, std::string("Folder"));
    CHECK_EQ(value(d, "Folders right in it"), std::string("2"));
    CHECK(sh::content_tree_detail(*store(), {}).fields.empty());
}

// ------------------------------------------------------------- session --

namespace {

/// Posts wait here until the test runs them: the test's thread is the UI thread.
struct Loop {
    std::mutex m;
    std::vector<std::function<void()>> posted;
    int changed = 0;
    sh::ContentTreeSession::Env env() {
        sh::ContentTreeSession::Env e;
        e.post = [this](std::function<void()> f) {
            std::lock_guard<std::mutex> l(m);
            posted.push_back(std::move(f));
        };
        e.changed = [this] { ++changed; };
        return e;
    }
    void run() {
        std::vector<std::function<void()>> now;
        {
            std::lock_guard<std::mutex> l(m);
            now.swap(posted);
        }
        for (auto& f : now) f();
    }
    bool until(const std::function<bool()>& cond) {
        const auto t0 = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - t0 < std::chrono::seconds(20)) {
            run();
            if (cond()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }
};

struct SmallSource final : sh::ContentTreeSource {
    SmallContent content;
    std::vector<uint8_t> read_pack(uint32_t file_id) override { return content.read(file_id); }
    size_t packs() const override { return 2; }
};

/// Every pack is there and each takes a while.
struct SlowSource final : sh::ContentTreeSource {
    SmallContent content;
    std::shared_ptr<std::atomic<int>> packs_read = std::make_shared<std::atomic<int>>(0);
    std::vector<uint8_t> read_pack(uint32_t file_id) override {
        ++*packs_read;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return file_id == castlemist::cschema::CONTENT_ROOT_FILE_ID ? content.root : content.second;
    }
};

struct NoSource final : sh::ContentTreeSource {
    std::vector<uint8_t> read_pack(uint32_t) override { return {}; }
};

struct ThrowingSource final : sh::ContentTreeSource {
    std::vector<uint8_t> read_pack(uint32_t) override { throw std::runtime_error("disk gone"); }
};

} // namespace

CM_TEST(shell_content_tree, session_loads_once_and_the_newest_filter_wins) {
    Loop loop;
    sh::ContentTreeSession session(loop.env());
    session.set_filter(filter("skill"));  // before anything is read: kept
    session.load(std::make_unique<SmallSource>());
    CHECK(session.state().loading);
    CHECK_EQ(session.state().packs_total, 2u);
    CHECK(loop.until([&] { return session.state().view != nullptr; }));
    if (!session.state().view) return;
    CHECK_FALSE(session.state().loading);
    CHECK_FALSE(session.state().filtering);
    CHECK_EQ(session.state().packs_done, 2u);
    CHECK(session.state().view->filter == filter("skill"));
    const auto first = session.state().store;
    session.load(std::make_unique<SmallSource>());  // there already
    CHECK_FALSE(session.state().loading);
    CHECK(session.state().store == first);
    for (const char* t : {"m", "ma", "map"}) session.set_filter(filter(t));
    CHECK(session.state().filtering);
    CHECK(loop.until([&] { return !session.state().filtering; }));
    CHECK(session.state().view->filter == filter("map"));

    // The fields of the object picked last.
    session.read_fields(0);
    session.read_fields(1);
    CHECK(loop.until([&] { return session.state().fields != nullptr; }));
    CHECK(session.state().fields->object == 1);
}

CM_TEST(shell_content_tree, session_says_what_went_wrong_and_can_try_again) {
    Loop loop;
    sh::ContentTreeSession session(loop.env());
    session.load(nullptr);
    CHECK_FALSE(session.state().error.empty());
    session.load(std::make_unique<NoSource>());
    CHECK(session.state().error.empty());
    CHECK(loop.until([&] { return !session.state().loading; }));
    CHECK_FALSE(session.state().error.empty());
    session.load(std::make_unique<ThrowingSource>());
    CHECK(loop.until([&] { return !session.state().loading; }));
    CHECK(session.state().error.find("disk gone") != std::string::npos);
    session.load(std::make_unique<SmallSource>());
    CHECK(loop.until([&] { return session.state().view != nullptr; }));
    CHECK(session.state().error.empty());
}

// Closing, or another archive, while the packs are read: cancel() returns at once, the
// worker stops at its next pack and nothing of it arrives after.
CM_TEST(shell_content_tree, session_cancel_while_loading_does_not_wait) {
    Loop loop, next_loop;
    auto old_one = std::make_unique<sh::ContentTreeSession>(loop.env());
    auto src = std::make_unique<SlowSource>();
    const auto packs = src->packs_read;
    old_one->load(std::move(src));
    const auto t0 = std::chrono::steady_clock::now();
    while (*packs < 3 && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(10))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(*packs >= 3);
    old_one->cancel();
    CHECK_FALSE(old_one->finished());  // it did not wait for the pack that is being read
    CHECK_FALSE(old_one->state().loading);
    const int changed = loop.changed;

    // The next archive's session starts while the old worker still ends.
    sh::ContentTreeSession next(next_loop.env());
    next.load(std::make_unique<SmallSource>());
    CHECK(next_loop.until([&] { return next.state().view != nullptr; }));
    CHECK(loop.until([&] { return old_one->finished(); }));
    CHECK(*packs < 60);
    CHECK(old_one->state().store == nullptr);
    old_one.reset();
    loop.run();
    CHECK_EQ(loop.changed, changed);
    if (next.state().store) CHECK_EQ(next.state().store->size(), 9u);
}

CM_TEST(shell_content_tree, session_cancel_frees_the_store) {
    Loop loop;
    sh::ContentTreeSession session(loop.env());
    session.load(std::make_unique<SmallSource>());
    CHECK(loop.until([&] { return session.state().view != nullptr; }));
    const std::weak_ptr<const sh::ContentObjectStore> held = session.state().store;
    CHECK_FALSE(held.expired());
    session.cancel();
    CHECK(loop.until([&] { return session.finished(); }));
    CHECK(held.expired());
}

CM_TEST(shell_content_tree, viewer_registry_picks_the_tree) {
    sh::EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Content;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("content"));
    f.content_xml = true;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("content.xml"));
    f.content_tree = true;
    CHECK_EQ(std::string(sh::pick_viewer(f).id), std::string("content.tree"));
    CHECK(sh::pick_viewer(f).host == sh::ViewerHost::SlintCard);
    CHECK_EQ(sh::view_kind_of("content.tree", f, false), 68);
    f.kind = PreviewKind::Text;
    CHECK(std::string(sh::pick_viewer(f).id) != "content.tree");
}
