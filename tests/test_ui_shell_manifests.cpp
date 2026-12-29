/// @file
/// @brief Tools > Manifests (castlemist/ui/shell_manifests.h): its search, matching, filters and
///        order over made-up lists, and the window's model over a made-up Local.dat.

#include "test_framework.h"

#include "asset_manifest_fixture.h"
#include "castlemist/ui/shell_manifests.h"

#include <algorithm>
#include <chrono>
#include <filesystem>

namespace {
namespace fs = std::filesystem;
namespace mk = cm_test_manifest;
using namespace castlemist;
using namespace castlemist::ui::shell;
using By = ManifestSearch::By;
using Rows = std::vector<uint32_t>;

int category(const char* name) {
    const auto& all = manifest_categories();
    return static_cast<int>(std::ranges::find(all, std::string(name)) - all.begin());
}

// Base 1 to 4 and 6 are in the archive: a texture, its larger one, a sound, a model and a map file.
std::vector<MftFileIdData> table() { return {{100, 1}, {102, 2}, {103, 3}, {104, 4}, {106, 6}, {900, 6}}; }

std::shared_ptr<const Catalog> catalogue() {
    auto c = std::make_shared<Catalog>();
    c->indexed = true;
    c->base_id = {1, 2, 3, 4, 6};
    for (Kind k : {Kind::TexDds, Kind::TexDds, Kind::PackedMp3, Kind::MeshStatic, Kind::Map}) c->kind.push_back(static_cast<uint8_t>(k));
    c->labels = {"Texture", "Sound", "Model", "Map"};
    c->label_rank = {3, 2, 1, 0};
    c->label = {0, 0, 1, 2, 3};
    c->size = {10, 20, 30, 40, 50};
    c->leaf = {0, 0, 0, 0, 0};
    for (uint32_t i = 0; i < c->base_id.size(); ++i) c->row_of_base[c->base_id[i]] = i;
    c->asset_names[3] = {"Big Oak", false, "trees/oak.model"};
    return c;
}

extract::LoadGroup group() {
    extract::LoadGroup g;
    g.ok = true;
    // asset, file, size: 11 has 12 as its larger version; 15 is not there; 16 only in another version.
    g.files = {{11, 100, 50, 0}, {12, 102, 500, 0}, {13, 103, 30, 0}, {14, 104, 40, 0}, {15, 777, 70, 0}, {900, 901, 60, 0}};
    g.streams = {{11, 12}, {13, 999}, {14, 14}};
    return g;
}

GroupFiles matched() { return match_group(group(), extract::FileTable(table(), 10), catalogue()); }

struct Scratch {
    fs::path root = fs::current_path() / ("cm_ui_manifests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) fs::remove(e.path(), ec);
        fs::remove(root, ec);
    }
    // MapOne holds the file of one named map, MapTwo of two, MapNone of none.
    fs::path local_dat() const {
        using mk::Group;
        const std::vector<Group> groups = {{50, 50, 0, 1, "Global"},  {51, 51, 0, 1, "MapOne"},  {52, 52, 0, 1, "MapTwo"},
                                           {53, 53, 0, 1, "MapNone"}, {60, 60, 0, 9, "English"}, {70, 70, 0, 9, "French"}};
        const fs::path p = root / "Local.dat";
        mk::write_archive(p, {{extract::kLoadListDirectory, mk::directory(9, groups)},
                              {50, mk::list(9, group().files, {{11, 12}})},
                              {51, mk::list(9, {{6, 106, 5, 0}, {13, 103, 30, 0}})},
                              {52, mk::list(9, {{6, 106, 5, 0}, {4, 104, 40, 0}})},
                              {53, mk::list(9, {{13, 103, 30, 0}})},
                              {60, mk::list(9, {{13, 103, 30, 0}})},
                              {70, mk::list(9, {{70, 770, 30, 0}, {71, 771, 30, 0}})}});
        return p;
    }
};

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

struct App {
    fs::path local, kept;
    uint64_t archive = 1, epoch = 1;
    bool open = true;
    Rows opened;
    // No path of an archive: the previews stay out of it.
    ManifestTool::Host host() {
        ManifestTool::Host h;
        h.local_dat = [this] { return local; };
        h.keep_local_dat = [this](const fs::path& p) { kept = p; };
        h.dat_path = [this] { return open ? std::string("none") : std::string(); };
        h.archive = [this] { return archive; };
        h.file_ids = [this](size_t& rows) {
            rows = open ? 10 : 0;
            return open ? table() : std::vector<MftFileIdData>();
        };
        h.catalog = [this] { return open ? shared : nullptr; };
        h.maps = [] { return std::vector<std::pair<uint32_t, std::string>>{{106, "Queensdale"}, {104, "Lion's Arch"}}; };
        h.maps_serial = [] { return uint64_t(1); };
        h.name = [](uint32_t base, bool) {
            RowName n;
            if (base == 1) n.text = "Bark";
            if (base == 4) n.text = "Acorn", n.guess = true;
            return n;
        };
        h.named = [](Rows& out) -> ui::Sliced {
            out = {4, 1};
            co_await ui::Sliced::Pause{};
        };
        h.search = [](std::string text, Rows& names, Rows&) -> ui::Sliced {
            if (text == "bark") names = {1};
            co_await ui::Sliced::Pause{};
        };
        h.names_epoch = [this] { return epoch; };
        h.open = [this](uint32_t base) { opened.push_back(base); };
        return h;
    }
    std::shared_ptr<const Catalog> shared = catalogue();
};

int row_of(const ManifestTool& t, const std::string& name) {
    for (size_t i = 0; i < t.group_count(); ++i)
        if (t.group_row(i).name == name) return static_cast<int>(i);
    return -1;
}
bool settled(ManifestTool& t) { return pump_until([&] { return !t.busy(); }); }
} // namespace

CM_TEST(ui_manifests, the_search_box_knows_ids_and_words) {
    CHECK(parse_manifest_search("  ").by == By::Nothing);
    CHECK(parse_manifest_search(" 123 ").by == By::Any);
    CHECK_EQ(parse_manifest_search("123").id, 123u);
    CHECK(parse_manifest_search("Asset: 7").by == By::Asset);
    CHECK(parse_manifest_search("FILE:7").by == By::File);
    CHECK(parse_manifest_search("base:7").by == By::Base);
    CHECK(parse_manifest_search("Oak Bark").by == By::Text);
    CHECK_EQ(parse_manifest_search("Oak Bark").text, std::string("oak bark"));
    CHECK(parse_manifest_search("12a").by == By::Text);
    CHECK_EQ(parse_manifest_search("4294967295").id, UINT32_MAX);
    for (const char* bad : {"0", "4294967296", "99999999999999999999999999", "file:", "file:x", "base:-1"}) {
        CHECK(parse_manifest_search(bad).by == By::Invalid);
        CHECK_FALSE(manifest_id_matches(parse_manifest_search(bad), 0, 0, 0));
    }
}

CM_TEST(ui_manifests, plain_digits_are_a_start_and_a_prefix_is_exact) {
    const auto any = parse_manifest_search("12");
    CHECK(manifest_id_matches(any, 1234, 9, 9));
    CHECK(manifest_id_matches(any, 9, 12, 9));
    CHECK(manifest_id_matches(any, 9, 9, 129));
    CHECK_FALSE(manifest_id_matches(any, 312, 1, 0));
    const auto file = parse_manifest_search("file:12");
    CHECK(manifest_id_matches(file, 9, 12, 9));
    CHECK_FALSE(manifest_id_matches(file, 12, 120, 12));
}

CM_TEST(ui_manifests, a_group_is_matched_with_the_archive) {
    const GroupFiles g = matched();
    CHECK_EQ(g.files.size(), size_t(6));
    CHECK_EQ(g.files[0].base_id, 1u);
    CHECK_EQ(g.files[0].larger, 1u);
    CHECK_EQ(g.files[1].smaller, 0u);
    CHECK_EQ(g.files[2].larger, UINT32_MAX);   // its link leads out of the group
    CHECK_EQ(g.files[3].larger, UINT32_MAX);   // to itself
    CHECK_EQ(int(g.files[2].category), category("Sounds"));
    CHECK_EQ(g.files[4].base_id, 0u);
    CHECK_FALSE(g.files[4].other_version);
    CHECK_EQ(g.files[5].base_id, 0u);
    CHECK(g.files[5].other_version);
    CHECK_EQ(int(g.files[4].category), int(kNoCategory));
    // Without a catalogue the files are still found, without a kind.
    const GroupFiles bare = match_group(group(), extract::FileTable(table(), 10), nullptr);
    CHECK_EQ(bare.files[0].base_id, 1u);
    CHECK_EQ(int(bare.files[0].category), int(kNoCategory));
}

CM_TEST(ui_manifests, files_are_counted_filtered_and_searched) {
    const GroupFiles g = matched();
    FileQuery q;
    FileList l = list_files(g, q);
    CHECK_EQ(l.all, size_t(6));
    CHECK_EQ(l.missing, size_t(2));
    CHECK_EQ(l.bytes, uint64_t(750));
    CHECK_EQ(l.counts[size_t(category("Textures"))], size_t(2));
    q.category = category("Sounds");
    l = list_files(g, q);
    CHECK(l.rows == Rows{2});
    CHECK_EQ(l.all, size_t(6));   // the other tabs keep their counts
    q.category = kMissingFiles;
    CHECK(list_files(g, q).rows == (Rows{4, 5}));
    q.category = kAllFiles;
    q.search = parse_manifest_search("file:104");
    CHECK(list_files(g, q).rows == Rows{3});
    q.search = parse_manifest_search("oak");       // the catalogue's own name, any case
    CHECK(list_files(g, q).rows == Rows{3});
    q.search = parse_manifest_search("bark");
    CHECK(list_files(g, q).rows.empty());
    q.name_hits = {1};
    CHECK(list_files(g, q).rows == Rows{0});
}

CM_TEST(ui_manifests, every_column_sorts_both_ways) {
    const GroupFiles g = matched();
    FileQuery q;
    q.column = FileColumn::Size;
    CHECK(list_files(g, q).rows == (Rows{2, 3, 0, 5, 4, 1}));
    q.ascending = false;
    CHECK(list_files(g, q).rows == (Rows{1, 4, 5, 0, 3, 2}));
    q.column = FileColumn::Type;
    q.ascending = true;
    CHECK(list_files(g, q).rows == (Rows{3, 2, 0, 1, 4, 5}));   // Model, Sound, Texture; equal ones as listed
    q.column = FileColumn::AssetId;
    CHECK(list_files(g, q).rows == (Rows{0, 1, 2, 3, 4, 5}));
    q.column = FileColumn::Name;
    q.names = std::make_shared<const std::vector<NameKey>>(std::vector<NameKey>{{"oak", 0}, {}, {"bark", 0}, {"ash", 1}, {}, {}});
    CHECK(list_files(g, q).rows == (Rows{2, 0, 3, 1, 4, 5}));   // names, guesses, the rest
    q.ascending = false;
    CHECK(list_files(g, q).rows == (Rows{0, 2, 3, 1, 4, 5}));
    q.names = nullptr;                                          // not gathered: the list's own order
    CHECK(list_files(g, q).rows == (Rows{0, 1, 2, 3, 4, 5}));
}

CM_TEST(ui_manifests, a_map_group_has_a_name_only_with_proof) {
    const Scratch s;
    App app;
    app.local = s.local_dat();
    ManifestTool t(app.host());
    t.start();
    CHECK(settled(t));
    CHECK_EQ(t.group_count(), size_t(6));
    CHECK_EQ(t.group_row(size_t(row_of(t, "MapOne"))).note, std::string("Queensdale"));
    CHECK_EQ(t.group_row(size_t(row_of(t, "MapTwo"))).note, std::string("2 maps"));
    CHECK_EQ(t.group_row(size_t(row_of(t, "MapNone"))).note, std::string());
    const auto french = t.group_row(size_t(row_of(t, "French")));
    CHECK_EQ(french.note, std::string("Language pack not installed"));
    CHECK(french.dim);
    CHECK_FALSE(t.group_row(size_t(row_of(t, "English"))).dim);
    CHECK_EQ(t.group_row(size_t(row_of(t, "Global"))).note, std::string("2 missing"));
    t.filter_groups("queens");
    CHECK_EQ(t.group_count(), size_t(1));
    t.filter_groups("file:103");
    CHECK_EQ(t.group_count(), size_t(4));
    t.filter_groups("");
    t.order_groups(ManifestTool::GroupOrder::Files);
    CHECK_EQ(t.group_row(0).name, std::string("Global"));
}

CM_TEST(ui_manifests, a_group_opens_filters_sorts_and_opens_a_file) {
    const Scratch s;
    App app;
    app.local = s.local_dat();
    ManifestTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.pick_group(row_of(t, "Global"));
    CHECK(settled(t));
    CHECK_EQ(t.file_count(), size_t(6));
    const auto tabs = t.tabs();   // CHECK_EQ keeps references
    CHECK_EQ(tabs.front().label, std::string("Everything"));
    CHECK_EQ(tabs[1].label, std::string("Models"));
    CHECK_EQ(tabs.back().category, kMissingFiles);

    t.filter_files("bark");
    CHECK(settled(t));
    CHECK_EQ(t.file_count(), size_t(1));
    CHECK_EQ(t.file_row(0).name, std::string("Bark"));
    CHECK(t.file_row(0).link);
    t.pick(0);
    CHECK(t.picked().can_open_larger);
    CHECK(t.picked().note.find("102") != std::string::npos);
    t.open_picked();
    t.open_larger();
    CHECK(app.opened == (Rows{1, 2}));

    // The picked file stays picked when the list changes around it.
    t.filter_files("");
    t.sort_by(FileColumn::Name);
    CHECK(settled(t));
    CHECK_EQ(t.file_row(0).name, std::string("Bark"));
    CHECK_EQ(t.file_row(1).name, std::string("Acorn"));
    CHECK(t.file_row(1).guess);
    CHECK_EQ(t.picked_row(), 0);
    t.sort_by(FileColumn::Size);
    CHECK_FALSE(t.ascending());
    CHECK(settled(t));
    CHECK_EQ(t.file_row(0).file_id, std::string("102"));

    t.pick_category(kMissingFiles);
    CHECK(settled(t));
    CHECK_EQ(t.file_count(), size_t(2));
    CHECK_EQ(t.file_row(0).name, std::string("Not in your Gw2.dat"));
    CHECK_EQ(t.file_row(1).name, std::string("Your Gw2.dat has another version of it"));
    CHECK(t.file_row(0).missing);
    t.pick(0);
    CHECK_FALSE(t.picked().can_open);
    t.open_picked();
    CHECK_EQ(app.opened.size(), size_t(2));

    // A group without missing files does not keep that tab.
    t.pick_group(row_of(t, "MapNone"));
    CHECK(settled(t));
    CHECK_EQ(t.category(), kAllFiles);
    CHECK_EQ(t.file_count(), size_t(1));
}

CM_TEST(ui_manifests, find_lists_the_groups_of_a_file) {
    const Scratch s;
    App app;
    app.local = s.local_dat();
    ManifestTool t(app.host());
    t.start();
    t.find(3);   // before anything was read
    CHECK(pump_until([&] { return !t.busy() && t.file_count() == 1; }));
    CHECK_EQ(t.group_count(), size_t(4));   // Global, MapOne, MapNone, English
    CHECK_EQ(t.file_row(0).file_id, std::string("103"));
    t.pick(0);
    CHECK(pump_until([&] { return !t.picked().groups.empty(); }));
    CHECK_EQ(t.picked().groups, std::string("English, Global, MapNone, MapOne"));
    t.find(2);
    CHECK(settled(t));
    CHECK_EQ(t.group_count(), size_t(1));
    t.find(9);   // in no group
    CHECK(settled(t));
    CHECK_EQ(t.group_count(), size_t(0));
    CHECK_EQ(t.file_count(), size_t(0));
}

CM_TEST(ui_manifests, another_archive_is_matched_again) {
    const Scratch s;
    App app;
    app.local = s.local_dat();
    app.open = false;
    ManifestTool t(app.host());
    t.start();
    CHECK(settled(t));
    t.pick_group(row_of(t, "Global"));
    CHECK(settled(t));
    CHECK_EQ(t.file_row(0).name, std::string("Gw2.dat is not open"));
    CHECK(t.status().find("Open Gw2.dat") != std::string::npos);
    app.open = true;
    ++app.archive;
    CHECK(pump_until([&] { return !t.busy() && t.file_count() && !t.file_row(0).missing; }));
    CHECK_EQ(t.group_name(), std::string("Global"));
}

CM_TEST(ui_manifests, a_file_that_does_not_read_says_why) {
    const Scratch s;
    App app;
    app.local = s.root / "none.dat";
    ManifestTool t(app.host());
    t.start();
    CHECK(settled(t));
    CHECK(t.failed());
    CHECK_FALSE(t.groups_empty_text().empty());
    CHECK(t.groups_empty_text().find("none.dat") == std::string::npos);   // no path
    // Choosing one that does not read is not remembered; one that reads is.
    std::ofstream(s.root / "bad.dat", std::ios::binary) << "nothing";
    t.choose(s.root / "bad.dat");
    CHECK(settled(t));
    CHECK(t.failed());
    CHECK(app.kept.empty());
    t.choose(s.local_dat());
    CHECK(settled(t));
    CHECK_FALSE(t.failed());
    CHECK_FALSE(app.kept.empty());
    CHECK_EQ(t.group_count(), size_t(6));
}
