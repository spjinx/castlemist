/// @file
/// @brief Tools > Files nothing uses (castlemist/ui/shell_unused.h): its filters and order over a
///        made-up report, and the window's model over a made-up archive.

#include "test_framework.h"

#include "file_links_fixture.h"
#include "castlemist/ui/shell_unused.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {
namespace fs = std::filesystem;
namespace mk = cm_test_links;
using namespace castlemist;
using namespace castlemist::ui::shell;
using extract::UnusedGroup;
using extract::UnusedReport;
using State = UnusedTool::State;
using Ids = std::vector<uint32_t>;

// Model 210 with material 310 and picture 410; picture 500; sound 600.
UnusedReport report() {
    UnusedReport r;
    r.labels = {"Model", "Shader", "Texture (DDS)", "Sound"};
    const auto item = [&](uint32_t base, uint32_t file, uint64_t size, Kind kind, uint32_t label, const char* lists) {
        r.items.push_back({base, file, size, kind, extract::unused_group(kind), label, lists, false});
    };
    item(1, 210, 10, Kind::MeshStatic, 0, "Global");
    item(2, 310, 20, Kind::Material, 1, "Global");
    item(3, 410, 30, Kind::TexDds, 2, "Global");
    item(4, 500, 40, Kind::TexDds, 2, "Ui");
    item(5, 600, 40, Kind::PackedMp3, 3, "Audio, Minimal");
    r.tops = {{0, 3, 0, 0, 60}, {3, 1, 0, 0, 40}, {4, 1, 0, 0, 40}};
    return r;
}
Ids tops(const UnusedQuery& q) { return list_unused(report(), q).tops; }

struct Scratch {
    fs::path root = fs::current_path() / ("cm_ui_unused_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) fs::remove(e.path(), ec);
        fs::remove(root, ec);
    }
};

bool pump_until(const std::function<bool()>& done, int budget_ms = 20000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}

// An archive where content 100 uses text 200; nothing uses model 210 (with 310) and text 400.
struct App {
    Scratch s;
    fs::path dat = s.root / "Gw2.dat", cache = s.root / "links.bin";
    uint64_t archive = 1, index = 1;
    std::string revision = "one";
    bool open = true;
    Ids opened;
    App() {
        const auto text = [](const char* t) { return mk::Bytes(t, t + std::strlen(t)); };
        cm_test_manifest::write_archive(dat, {{100, mk::pack("cntc", {200})}, {200, text("used text")}, {210, mk::pack("MODL", {310})},
                                              {310, mk::pack("AMAT", {200})}, {400, text("Nobody reads this line.")}});
    }
    UnusedTool::Host host() {
        UnusedTool::Host h;
        h.dat_path = [this] { return open ? dat.string() : std::string(); };
        h.archive = [this] { return archive; };
        h.revision = [this] { return revision; };
        h.index = [this] { return index; };
        h.tables = [this](SharedList<MftData>& entries, SharedList<MftFileIdData>& ids) {
            Gw2Dat d;
            load_dat_file(d, dat.string());
            entries = d.mft_data_list;
            ids = d.mft_file_id_data_list;
        };
        h.rows = [](std::vector<db::CatalogInput>& rows) {
            const auto add = [&](const char* type, const char* container, uint64_t size) {
                db::CatalogInput r;
                r.base_id = static_cast<uint32_t>(rows.size() + 1);
                r.type = type, r.container = container, r.size = size;
                rows.push_back(r);
            };
            rows.clear();
            add("binary", "", 1), add("binary", "", 1);
            add("packfile", "cntc", 50), add("text", "", 9), add("packfile", "MODL", 50), add("packfile", "AMAT", 60), add("text", "", 23);
            return true;
        };
        h.cache = [this] { return cache; };
        h.program = [this] { return s.root / "Gw2-64.exe"; };
        h.local_dat = [this] { return s.root / "Local.dat"; };
        h.name = [](uint32_t base, bool) {
            RowName n;
            if (base == 5) n.text = "Oak", n.guess = true;
            return n;
        };
        h.search = [](std::string text, Ids& names, Ids& guesses) -> ui::Sliced {
            (void)names;
            if (std::string("oak").find(text) != std::string::npos) guesses = {5};
            co_return;
        };
        h.open = [this](uint32_t base) { opened.push_back(base); };
        return h;
    }
};
bool settled(const UnusedTool& t) {
    return pump_until([&] { return !t.busy() && t.picked().state != UnusedTool::PictureState::Loading; });
}
} // namespace

CM_TEST(ui_unused, files_are_counted_filtered_and_searched) {
    UnusedQuery q;
    UnusedList l = list_unused(report(), q);
    CHECK(l.tops == (Ids{0, 1, 2}));
    CHECK_EQ(l.all, size_t(3));
    CHECK_EQ(l.files, size_t(5));
    CHECK_EQ(l.bytes, uint64_t(140));
    CHECK_EQ(l.counts[static_cast<size_t>(UnusedGroup::Pictures)], size_t(1));   // 410 stands under its model
    q.group = static_cast<int>(UnusedGroup::Sounds);
    l = list_unused(report(), q);
    CHECK(l.tops == (Ids{2}));
    CHECK_EQ(l.all, size_t(3));
    q.group = kAllGroups;
    q.search = parse_manifest_search("41");
    l = list_unused(report(), q);
    CHECK(l.tops == (Ids{0}));      // by a file under it, which is then on show
    CHECK(l.inside == (Ids{0}));
    q.search = parse_manifest_search("base:4");
    CHECK(tops(q) == (Ids{1}));
    q.search = parse_manifest_search("texture");
    CHECK(tops(q) == (Ids{0, 1}));
    q.search = parse_manifest_search("minimal");
    CHECK(tops(q) == (Ids{2}));
    q.search = parse_manifest_search("oak");
    CHECK(tops(q).empty());
    q.name_hits = {1, 5};
    CHECK(tops(q) == (Ids{0, 2}));
    q.search = parse_manifest_search("file:x");
    CHECK(tops(q).empty());
}

CM_TEST(ui_unused, files_are_sorted) {
    UnusedQuery q;
    q.column = UnusedColumn::FileId;
    CHECK(tops(q) == (Ids{2, 1, 0}));
    q.ascending = true;
    CHECK(tops(q) == (Ids{0, 1, 2}));
    q.column = UnusedColumn::Size;
    CHECK(tops(q) == (Ids{1, 2, 0}));   // equal ones by file id
    q.column = UnusedColumn::Type;
    CHECK(tops(q) == (Ids{0, 2, 1}));
    q.column = UnusedColumn::Lists;
    CHECK(tops(q) == (Ids{2, 0, 1}));
}

CM_TEST(ui_unused, times_are_spoken) {
    CHECK_EQ(spoken_time(0.7), std::string("1 second"));
    CHECK_EQ(spoken_time(59), std::string("59 seconds"));
    CHECK_EQ(spoken_time(60), std::string("1 minute"));
    CHECK_EQ(spoken_time(111.3), std::string("1 minute 51 seconds"));
    CHECK_EQ(spoken_time(-1), std::string("0 seconds"));
}

CM_TEST(ui_unused, the_button_makes_the_list_and_it_is_kept) {
    App app;
    UnusedTool t(app.host());
    unsigned changes = 0;
    t.on_change = [&](unsigned c) { changes |= c; };
    t.start();
    CHECK(settled(t));
    CHECK(t.state() == State::Ask);
    CHECK(t.message().find("1 to 5 minutes") != std::string::npos);
    CHECK_EQ(t.row_count(), size_t(0));
    t.scan();
    CHECK(t.state() == State::Scanning);
    CHECK(settled(t));
    CHECK(t.state() == State::Ready);
    CHECK(changes & UnusedTool::Files);
    CHECK(fs::exists(app.cache));
    CHECK_EQ(t.row_count(), size_t(2));
    CHECK(t.warning().find("Gw2-64.exe") != std::string::npos);
    CHECK(t.status().find("2 files are used, 3 are not") == 0);
    // Another window finds the kept result.
    UnusedTool again(app.host());
    again.start();
    CHECK(settled(again));
    CHECK(again.state() == State::Ready);
    CHECK_EQ(again.row_count(), size_t(2));
}

CM_TEST(ui_unused, rows_unfold_and_are_found) {
    App app;
    UnusedTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.scan();
    CHECK(settled(t));
    // The largest first: the model with its material.
    UnusedTool::Row r = t.row(0);
    CHECK_EQ(r.file_id, std::string("210"));
    CHECK_EQ(r.name, std::string("Oak"));
    CHECK(r.guess);
    CHECK(r.can_unfold);
    CHECK_FALSE(r.unfolded);
    CHECK_EQ(r.note, std::string("with 1 file only it uses"));
    t.unfold(0);
    CHECK_EQ(t.row_count(), size_t(3));
    CHECK(t.row(0).unfolded);
    CHECK(t.row(1).member);
    CHECK_EQ(t.row(1).name, std::string("File 310"));
    t.pick(1);
    CHECK(settled(t));
    CHECK(t.picked().note.find("Only file 210") == 0);
    t.open_picked();
    CHECK(app.opened == (Ids{6}));
    t.unfold(1);   // from a file under it too
    CHECK_EQ(t.row_count(), size_t(2));
    CHECK_EQ(t.picked_row(), -1);
    t.unfold(1);   // nothing under it
    CHECK_EQ(t.row_count(), size_t(2));
    t.pick(1);
    CHECK(settled(t));
    CHECK_EQ(t.picked().text, std::string("Nobody reads this line."));
    t.filter_files("310");
    CHECK_EQ(t.row_count(), size_t(2));    // the material on show under its model
    t.filter_files("oak");
    CHECK(settled(t));
    CHECK_EQ(t.row_count(), size_t(1));
    t.filter_files("");
    t.pick_group(static_cast<int>(UnusedGroup::Texts));
    CHECK_EQ(t.row_count(), size_t(1));
    CHECK_EQ(t.tabs().size(), size_t(3));
    CHECK_EQ(t.tabs()[0].count, size_t(2));
    t.sort_by(UnusedColumn::FileId);
    CHECK(t.ascending());
    t.sort_by(UnusedColumn::FileId);
    CHECK_FALSE(t.ascending());
    CHECK(t.row(99).file_id.empty());
    CHECK(t.small_picture(99, 44) == nullptr);
}

CM_TEST(ui_unused, a_pass_can_be_cancelled) {
    App app;
    UnusedTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.scan();
    t.cancel();
    CHECK(t.state() == State::Ask);
    Sleep(300);
    CHECK(settled(t));
    CHECK(t.state() == State::Ask);    // its end no longer counts
    CHECK_EQ(t.row_count(), size_t(0));
    t.scan();
    CHECK(settled(t));
    CHECK(t.state() == State::Ready);
}

CM_TEST(ui_unused, another_archive_starts_again) {
    App app;
    UnusedTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.scan();
    CHECK(settled(t));
    t.pick(0);
    app.revision = "two";    // the game was updated: the kept result is of the old one
    app.archive = 2;
    t.open_picked();
    CHECK(app.opened.empty());
    CHECK(pump_until([&] { return t.state() == State::Ask; }));
    app.index = 0;
    CHECK(pump_until([&] { return t.state() == State::NoIndex; }));
    CHECK(t.message().find("index") != std::string::npos);
    app.open = false;
    app.archive = 3;
    CHECK(pump_until([&] { return t.state() == State::NoArchive; }));
    t.scan();
    CHECK(t.state() == State::NoArchive);
}

CM_TEST(ui_unused, the_list_on_show_is_saved) {
    App app;
    UnusedTool t(app.host());
    std::string error;
    CHECK_FALSE(t.save(app.s.root / "early.csv", error));
    CHECK_FALSE(error.empty());
    t.start();
    CHECK(settled(t));
    t.scan();
    CHECK(settled(t));
    const auto read = [](const fs::path& p) {
        std::ostringstream out;
        out << std::ifstream(p, std::ios::binary).rdbuf();
        return out.str();
    };
    CHECK(t.save(app.s.root / "list.CSV", error));
    const std::string csv = read(app.s.root / "list.CSV");
    CHECK(csv.find("310,210,6,") != std::string::npos);
    CHECK(csv.find("~ Oak") != std::string::npos);
    t.pick_group(static_cast<int>(UnusedGroup::Texts));
    CHECK(t.save(app.s.root / "list.txt", error));
    const std::string text = read(app.s.root / "list.txt");
    CHECK(text.find("400  ") != std::string::npos);
    CHECK(text.find("210  ") == std::string::npos);
}
