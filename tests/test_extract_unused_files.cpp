/// @file
/// @brief Links between files and the files nothing uses (castlemist/extract/file_links.h,
///        unused_files.h), over made-up files, a made-up archive and a made-up program.

#include "test_framework.h"

#include "file_links_fixture.h"
#include "castlemist/extract/file_links.h"
#include "castlemist/extract/unused_files.h"

#include <chrono>
#include <filesystem>
#include <fstream>

namespace {
namespace fs = std::filesystem;
namespace mk = cm_test_links;
using namespace castlemist::extract;
using castlemist::db::CatalogInput;
using castlemist::db::Kind;
using Ids = std::vector<uint32_t>;

struct Scratch {
    fs::path root = fs::current_path() / ("cm_unused_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch() { CHECK(fs::create_directory(root)); }
    ~Scratch() {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) fs::remove(e.path(), ec);
        fs::remove(root, ec);
    }
};

// The made-up archive. Base ids: 1 and 2 are its own parts, the files follow in this order.
//   content 100 -> model 200 -> material 300 -> picture 400
//   model 210 -> material 310 -> picture 410, picture 400     nobody uses 210
//   model 220 <-> model 230                                   only each other
//   picture 500, which has the id 501 too; content 100 uses 501
//   model 240: cut off, so what it uses is not known
//   picture 510: only a map's start list (520) names it
const std::vector<std::pair<uint32_t, mk::Bytes>> kFiles = {
    {100, mk::pack("cntc", {200, 501, 520, 999999})}, {200, mk::pack("MODL", {300})}, {210, mk::pack("MODL", {310}, "main", 4)},
    {220, mk::pack("MODL", {230})},                   {230, mk::pack("MODL", {220})}, {240, {}},
    {300, mk::pack("AMAT", {400, 400})},              {310, mk::pack("AMAT", {410, 400})}, {400, {'A', 'T', 'E', 'X', 1}},
    {410, {'A', 'T', 'E', 'X', 2}},                   {500, {'A', 'T', 'E', 'X', 3}}, {510, {'A', 'T', 'E', 'X', 4}},
    {520, mk::pack("prlt", {510})}};

struct Made {
    Scratch s;
    LinkScanInput in;
    std::vector<CatalogInput> rows;
    explicit Made(const std::vector<std::pair<uint32_t, mk::Bytes>>& more = {}) {   // more: base ids after the others
        auto files = kFiles;
        files[5].second = mk::pack("MODL", {400});
        files[5].second.resize(files[5].second.size() - 9);
        in.dat_path = (s.root / "Gw2.dat").string();
        in.archive = "made-up";
        files.insert(files.end(), more.begin(), more.end());
        cm_test_manifest::write_archive(in.dat_path, files, {{501, base(500)}});
        Gw2Dat dat;
        load_dat_file(dat, in.dat_path);
        in.entries = dat.mft_data_list;
        in.ids = dat.mft_file_id_data_list;
        rows = {row(1, "binary", ""), row(2, "binary", "")};
        for (size_t i = 0; i < files.size(); ++i) {
            const mk::Bytes& bytes = files[i].second;
            const bool pack = bytes[0] == 'P';
            CatalogInput r = row(static_cast<uint32_t>(i + 3), pack ? "packfile" : "texture", pack ? std::string(bytes.begin() + 8, bytes.begin() + 12) : "");
            r.magic = pack ? "" : "ATEX";
            r.size = bytes.size();
            r.geom = r.container == "MODL";
            r.fact = r.geom ? "gsm" : "";
            rows.push_back(r);
        }
    }
    static CatalogInput row(uint32_t base, const char* type, const std::string& container) {
        CatalogInput r;
        r.base_id = base;
        r.type = type;
        r.container = container;
        r.size = 1;
        return r;
    }
    static uint32_t base(uint32_t file) {
        for (size_t i = 0; i < kFiles.size(); ++i)
            if (kFiles[i].first == file) return static_cast<uint32_t>(i + 3);
        return 0;
    }
    LinkGraph scan() {
        LinkGraph g;
        std::string error;
        CHECK(scan_links(in, g, std::atomic<bool>{false}, error, {}, 2));
        return g;
    }
    UnusedSources sources(const LinkGraph& g) const {
        UnusedSources u;
        u.links = &g;
        u.dat_path = in.dat_path;
        u.entries = in.entries;
        u.ids = in.ids;
        u.rows = rows;
        return u;
    }
};

Ids bases(const Ids& files) {
    Ids out;
    for (uint32_t f : files) out.push_back(Made::base(f));
    std::ranges::sort(out);
    return out;
}
Ids links_of(const LinkGraph& g, uint32_t file) {
    const auto l = g.links(Made::base(file));
    return {l.begin(), l.end()};
}
// The report's tops with their members, by file id.
std::vector<Ids> groups_of(const UnusedReport& r) {
    std::vector<Ids> out;
    for (const auto& t : r.tops) {
        out.emplace_back();
        for (uint32_t i = t.first; i < t.first + t.count; ++i) out.back().push_back(r.items[i].file_id);
    }
    return out;
}
} // namespace

CM_TEST(unused_files, a_file_gives_the_files_it_names) {
    for (size_t pointer : {8, 4}) {
        const FileLinks f = read_file_links(mk::pack("MODL", {300, 70, 300, 3855157}, "main", pointer));
        CHECK(f.status == LinkRead::Read);
        CHECK(f.files == (Ids{70, 300, 3855157}));
    }
    CHECK(read_file_links(mk::pack("MODL", {300}, "GEOM")).files.empty());   // plain numbers
    CHECK(read_file_links(mk::pack("MODL", {})).status == LinkRead::Read);
    const std::string text = "PF is how this text starts";
    CHECK(read_file_links(std::vector<uint8_t>(text.begin() + 1, text.end())).status == LinkRead::NoPackfile);
    CHECK(read_file_links({}).status == LinkRead::NoPackfile);
}

CM_TEST(unused_files, the_collision_list_gives_pairs) {
    const FileLinks f = read_file_links(mk::pack("cmaC", {10, 11, 20, 21}));
    CHECK(f.files.empty());
    CHECK(f.pairs == (std::vector<std::pair<uint32_t, uint32_t>>{{10, 11}, {20, 21}}));
}

CM_TEST(unused_files, a_broken_file_never_reads_past_its_end) {
    const mk::Bytes whole = mk::pack("MODL", {300, 400, 500});
    for (size_t n = 0; n < whole.size(); ++n) {
        const std::vector<uint8_t> cut(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
        CHECK(read_file_links(cut).files.size() <= 3);
    }
    for (size_t at = 12; at < whole.size(); ++at) {   // each byte wrong once
        auto wrong = whole;
        wrong[at] ^= 0xff;
        CHECK(read_file_links(wrong).files.size() <= 3);
    }
    auto cut = whole;
    cut.pop_back();
    CHECK(read_file_links(cut).status == LinkRead::Damaged);
}

CM_TEST(unused_files, the_pass_links_an_archive) {
    Made m;
    for (const bool index : {false, true}) {
        if (index) m.in.closed = closed_entries(m.in.entries.size(), m.rows);
        const LinkGraph g = m.scan();
        CHECK_EQ(g.archive, std::string("made-up"));
        CHECK(links_of(g, 100) == bases({200, 500, 520}));   // 501 is another id of 500
        CHECK(links_of(g, 310) == bases({400, 410}));
        CHECK(links_of(g, 220) == bases({230}));
        CHECK(links_of(g, 400).empty());
        CHECK_EQ(g.gone, uint64_t(1));
        CHECK(g.read_of(Made::base(240)) == LinkRead::Damaged);
        CHECK(g.read_of(Made::base(400)) == (index ? LinkRead::NotOpened : LinkRead::NoPackfile));
        CHECK(g.read_of(0) == LinkRead::NotOpened);
        CHECK_EQ(count_reads(g).failed(), size_t(1));
    }
}

CM_TEST(unused_files, the_pass_can_be_stopped) {
    Made m;
    LinkGraph g;
    std::string error = "before";
    CHECK_FALSE(scan_links(m.in, g, std::atomic<bool>{true}, error));
    CHECK(error.empty());
    CHECK_EQ(g.entries(), size_t(0));
    m.in.dat_path = (m.s.root / "none.dat").string();
    CHECK_FALSE(scan_links(m.in, g, std::atomic<bool>{false}, error));
    CHECK_FALSE(error.empty());
    const std::atomic<bool> stop{true};
    const LinkGraph empty;
    Made n;
    CHECK(make_unused_report(n.sources(n.scan()), &stop).items.empty());
}

CM_TEST(unused_files, the_links_are_kept_for_one_archive) {
    Made m;
    const LinkGraph g = m.scan();
    const fs::path file = m.s.root / "file_links.bin";
    std::string error;
    CHECK(save_links(g, file, error));
    LinkGraph again;
    CHECK(load_links(again, file, "made-up"));
    CHECK(again.state == g.state);
    CHECK(again.first == g.first);
    CHECK(again.to == g.to);
    CHECK_EQ(again.gone, g.gone);
    CHECK_FALSE(load_links(again, file, "another"));    // after an update of the game
    CHECK_FALSE(load_links(again, file, "made-up2"));
    CHECK_FALSE(load_links(again, m.s.root / "none", "made-up"));
    std::vector<char> bytes(fs::file_size(file));
    std::ifstream(file, std::ios::binary).read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    const auto write = [&](const std::vector<char>& b) {
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(b.data(), static_cast<std::streamsize>(b.size()));
    };
    auto other = bytes;
    other[8] ^= 1;   // of another version of the reader
    write(other);
    CHECK_FALSE(load_links(again, file, "made-up"));
    other = bytes;
    other.back() ^= 1;
    write(other);
    CHECK_FALSE(load_links(again, file, "made-up"));
    bytes.pop_back();
    write(bytes);
    CHECK_FALSE(load_links(again, file, "made-up"));
    CHECK_EQ(again.entries(), size_t(0));
}

CM_TEST(unused_files, unused_files_stand_under_the_file_that_uses_them) {
    Made m;
    const LinkGraph g = m.scan();
    const UnusedReport r = make_unused_report(m.sources(g));
    // 400 is used by 300; 510 only by a start list; the archive's own two parts are left out.
    CHECK(groups_of(r) == (std::vector<Ids>{{210, 310, 410}, {220, 230}, {240}, {510}}));
    CHECK_EQ(r.used, size_t(6));   // 100, 200, 300, 400, 500, 520
    CHECK_EQ(r.tops[0].ring, 0u);
    CHECK_EQ(r.tops[1].ring, 2u);
    CHECK_FALSE(r.items[r.tops[0].first].start_list);
    CHECK(r.items[r.tops[3].first].start_list);
    CHECK(r.items[r.tops[0].first].group == UnusedGroup::Models);
    CHECK(r.items[r.tops[3].first].group == UnusedGroup::Pictures);
    CHECK_EQ(r.reads.failed(), size_t(1));
    CHECK_FALSE(r.program);
    CHECK(r.lists != LoadListsStatus::Ok);
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < 3; ++i) bytes += r.items[i].size;
    CHECK_EQ(r.tops[0].bytes, bytes);
}

CM_TEST(unused_files, the_program_and_the_load_lists_count) {
    Made m;
    const LinkGraph g = m.scan();
    UnusedSources in = m.sources(g);
    in.program = m.s.root / "Gw2-64.exe";
    in.local_dat = m.s.root / "Local.dat";
    const auto exe = mk::program(210, 230, 240);
    std::ofstream(in.program, std::ios::binary).write(reinterpret_cast<const char*>(exe.data()), static_cast<std::streamsize>(exe.size()));
    namespace lists = cm_test_manifest;
    lists::write_archive(in.local_dat, {{kLoadListDirectory, lists::directory(9, {{50, 50, 0, 1, "Global"}, {60, 60, 0, 1, "Ui"}})},
                                        {50, lists::list(9, {{510, 510, 1, 0}, {500, 500, 1, 0}, {240, 240, 1, 0}}, {{500, 510}})},
                                        {60, lists::list(9, {{240, 240, 1, 0}})}});
    const UnusedReport r = make_unused_report(in);
    CHECK(r.program);
    CHECK_EQ(r.program_files, size_t(2));
    CHECK(r.lists == LoadListsStatus::Ok);
    // 510 is the larger version of the used picture 500.
    CHECK(groups_of(r) == (std::vector<Ids>{{240}}));
    CHECK_EQ(r.items[0].lists, std::string("Ui, Global"));   // being in a list is no use
}

CM_TEST(unused_files, the_games_web_windows_name_files) {
    const auto text = [](std::string_view s) { return mk::Bytes(s.begin(), s.end()); };
    const std::vector<std::pair<uint32_t, mk::Bytes>> files = {
        {600, text("body{background:url('coui://file/500.png')} b{src:url(coui://file/601.ttf)}")},
        {601, text("font")},
        {602, text("<link href=\"coui://file/600.css\"><a href='coui://file/99999999999'><img src=\"coui://atex/7\">coui://file/")},
        {603, text(R"({"views":[{"main":602,"width":604,"icon":"604","maskRight":606,"tabs":[{"icon":605},{}]},7],"x":604})")},
        {604, text("not used")},
        {605, text("picture")},
        {606, text("{\"views\":[")},   // cut off
        {kWebWindowsFile, text(R"({"addons":{"ui_One":603,"ui_Gone":700,"ui_Odd":null}})")}};
    const auto read = [&](uint32_t file) {
        const auto it = std::ranges::find(files, file, &std::pair<uint32_t, mk::Bytes>::first);
        return it == files.end() ? mk::Bytes{} : it->second;
    };
    CHECK(read_web_windows(read) == (Ids{600, 601, 602, 603, 605, 606, kWebWindowsFile}));   // 500 and 700 are not there
    CHECK(read_web_windows([](uint32_t) { return mk::Bytes{}; }).empty());

    Made m(files);
    const LinkGraph g = m.scan();
    const std::vector<Ids> groups = groups_of(make_unused_report(m.sources(g)));
    CHECK(groups == (std::vector<Ids>{{210, 310, 410}, {220, 230}, {240}, {510}, {604}}));
}

CM_TEST(unused_files, the_programs_constants_name_files) {
    std::vector<MftFileIdData> ids = {{210, 1}, {230, 2}, {240, 3}};
    const FileTable table(ids, 3);
    const auto exe = mk::program(210, 230, 240);
    const ProgramFiles p = read_program_files(std::span<const uint8_t>(exe), table);
    CHECK(p.read);
    CHECK(p.files == (Ids{210, 230}));
    CHECK_EQ(p.by_reference, size_t(1));
    CHECK_EQ(p.by_path, size_t(1));
    CHECK_FALSE(read_program_files(std::span<const uint8_t>(), table).read);
    for (size_t n = 0; n < exe.size(); n += 7) {   // cut anywhere
        const auto cut = std::span(exe).first(n);
        CHECK(read_program_files(cut, table).files.size() <= 2);
    }
    CHECK_FALSE(read_program_files(fs::path("no such program.exe"), table).read);
}

CM_TEST(unused_files, shared_files_stand_once) {
    // 1 and 2 are not used, and both use 3; 3 uses 4; 5 and 6 are a picture and its larger one.
    const LinkGraph g = make_link_graph(6, {{1, 3}, {2, 3}, {3, 4}, {4, 4}, {9, 1}});
    const Ids ids = {10, 20, 30, 40, 50, 60};
    const std::vector<Kind> kinds = {Kind::MeshStatic, Kind::MeshStatic, Kind::Material, Kind::TexDds, Kind::TexDds, Kind::TexDds};
    const std::vector<std::pair<uint32_t, uint32_t>> larger = {{5, 6}};
    const UnusedFiles f = find_unused({&g, ids, kinds, {}, larger});
    CHECK_EQ(f.tops.size(), size_t(3));
    CHECK(f.tops[0].members == (Ids{3, 4}));
    CHECK(f.tops[1].members.empty());
    CHECK_EQ(f.tops[1].shared, 2u);
    CHECK_EQ(f.tops[2].base, 5u);
    CHECK(f.tops[2].members == (Ids{6}));
    CHECK_EQ(f.tops[2].ring, 0u);   // one picture, not a ring
    CHECK_EQ(f.files, size_t(6));
    const Ids asked = {1, 6};
    const UnusedFiles used = find_unused({&g, ids, kinds, asked, larger});
    CHECK_EQ(used.tops.size(), size_t(1));
    CHECK_EQ(used.used, size_t(5));
}

CM_TEST(unused_files, larger_pictures_without_the_load_lists) {
    const std::vector<MftFileIdData> ids = {{10, 1}, {11, 2}, {12, 3}, {14, 4}};
    std::vector<CatalogInput> rows;
    for (uint32_t base = 1; base <= 4; ++base) {
        CatalogInput r = Made::row(base, "texture", "");
        r.width = r.height = base == 1 ? 64 : 128;
        rows.push_back(r);
    }
    CHECK(larger_pictures(ids, rows) == (std::vector<std::pair<uint32_t, uint32_t>>{{1, 2}}));
}

CM_TEST(unused_files, every_kind_has_a_group) {
    for (int k = 0; k < static_cast<int>(Kind::Count); ++k) CHECK(unused_group(static_cast<Kind>(k)) < UnusedGroup::Count);
    CHECK(unused_group(Kind::MeshAnimated) == UnusedGroup::Models);
    CHECK(unused_group(Kind::Animations) == UnusedGroup::Animations);
    CHECK(unused_group(Kind::PackedMp3) == UnusedGroup::Sounds);
    CHECK(unused_group(Kind::Bink) == UnusedGroup::Movies);
    CHECK(unused_group(Kind::TextJson) == UnusedGroup::Texts);
    CHECK_EQ(std::string(unused_group_name(UnusedGroup::Other)), std::string("Other"));
    CHECK_EQ(std::string(unused_group_name(UnusedGroup::Count)), std::string());
}

CM_TEST(unused_files, the_list_is_saved_as_a_table_or_text) {
    Made m;
    const LinkGraph g = m.scan();
    const UnusedReport r = make_unused_report(m.sources(g));
    const Ids tops = {1, 0};
    auto rows = unused_rows(r, [](uint32_t base) { return base == Made::base(310) ? std::string("=1+1, \"oak\"") : std::string(); }, &tops);
    CHECK_EQ(rows.size(), size_t(5));
    CHECK_EQ(rows[0].file_id, 220u);
    CHECK_EQ(rows[3].top_file_id, 210u);
    CHECK_EQ(unused_rows(r).size(), r.items.size());
    const std::string csv = unused_list_text(rows, true, "about");
    CHECK(csv.starts_with("\xEF\xBB\xBF" "File ID,"));
    CHECK(csv.find("about") == std::string::npos);
    CHECK(csv.find("\r\n310,210," + std::to_string(Made::base(310)) + ",") != std::string::npos);
    CHECK(csv.find("\"'=1+1, \"\"oak\"\"\"") != std::string::npos);   // no formula for the spreadsheet
    CHECK_EQ(std::ranges::count(csv, '\n'), std::ptrdiff_t(6));
    const std::string text = unused_list_text(rows, false, "about");
    CHECK(text.find("about\r\n\r\n220  ") != std::string::npos);
    CHECK(text.find("\r\n    310  ") != std::string::npos);
}
