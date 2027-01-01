/// @file Share the browser's data checks with the command line. No saved preferences,
///       API checks, file lists or free text from Data status enter this snapshot.
#include "detail/problem_facts.h"

#include "castlemist/core/text.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/db/data_status.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/avatar_manifest.h"

#include <charconv>
#include <fstream>
#include <sstream>

namespace castlemist::ui::shell {
namespace {
namespace fs = std::filesystem;

std::string number(const std::string& value) {
    unsigned n{};
    const char* end = value.data() + value.size();
    const auto r = std::from_chars(value.data(), end, n);
    return r.ec == std::errc{} && r.ptr == end ? std::to_string(n) : "unknown";
}

std::string file_state(const fs::path& path, db::Freshness state) {
    std::error_code ec;
    const auto bytes = fs::file_size(path, ec);
    if (path.empty() || ec == std::errc::no_such_file_or_directory) return "missing";
    if (ec) return "cannot check";
    return std::to_string(bytes) + " bytes, " + db::to_string(state);
}

void data(std::ostringstream& out, const ReportFiles& f, const BrowserFacts* browser) {
    using F = db::Freshness;
    db::DatFingerprint fp{};
    std::string revision;
    size_t entries = 0;
    if (!f.dat.empty()) {
        if (browser && browser->archive_open) {
            fp = browser->archive;
            entries = browser->entries;
            revision = browser->revision;
        } else if (auto disk = db::read_dat_fingerprint(f.dat)) fp = *disk;
    }
    auto meta = f.index.empty() ? std::map<std::string, std::string>{} : db::index_meta(f.index);
    const auto index = db::judge_index(meta, fp, entries, core::to_ansi(f.dat.wstring()), revision).state;
    out << "Archive: ";
    if (!fp.valid()) out << (f.dat.empty() ? "not open" : "cannot read");
    else {
        out << fp.file_size << " bytes";
        DatHeader header{};
        if (std::ifstream(f.dat, std::ios::binary).read(reinterpret_cast<char*>(&header), sizeof header))
            out << ", layout " << unsigned(header.version);
        if (browser && db::read_dat_fingerprint(f.dat) != fp) out << ", changed or gone on disk";
        out << ", build " << (index == F::Ok ? number(meta["game_build"]) : "unknown");
    }
    out << "\nIndex: " << file_state(f.index, index) << ", layout " << number(meta[db::kMetaSchemaVersion]);
    db::StampStore stamps;
    stamps.load(report::app_folder() / L"data_stamps.json");
    const auto names = f.cmap.empty() ? fs::path{} : f.cmap.parent_path() / L"content_names.tsv";
    uint32_t layout{};
    const bool read = !f.cmap.empty() && std::ifstream(f.cmap, std::ios::binary).read(reinterpret_cast<char*>(&layout), sizeof layout);
    const auto map = db::judge_content_map(read && cmap::other_layout(f.cmap.wstring()), stamps.get("content_map"), fp);
    out << "\nContent map: " << file_state(f.cmap, map.state);
    if (read) {
        // On disk the tag is GC2N, GC3N, ... GCAN, GCBN, etc. Don't print arbitrary input bytes.
        const auto code = static_cast<char>(layout >> 16);
        if ((layout & 0xff00ffff) == 0x4e004347 && ((code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')))
            out << ", layout GC" << code << 'N';
        else out << ", unrecognized layout";
    }
    out << "\nTemplate: " << file_state(f.tpl, browser ? browser->template_state : F::Unknown);
    out << "\nGame names: " << file_state(names, db::judge_stamped(stamps.get("content_names"), fp).state) << '\n';
}

} // namespace

std::string ProblemReport::preview(std::wstring_view note) const {
    const auto clean = report::description(note, roots);
    return "Castlemist problem report\n" + (clean.empty() ? std::string{} : "What happened: " + clean + "\n") + details;
}

ProblemReport make_problem_report(ReportFiles f, unsigned scale, const BrowserFacts* browser) {
    for (auto* path : {&f.dat, &f.index, &f.cmap, &f.tpl}) {
        if (_wcsicmp(path->filename().c_str(), L"Local.dat") == 0) path->clear();
    }
    std::ostringstream out;
    out << "Version " CASTLEMIST_VERSION_STRING "   Commit " << ripper::castlemist_build_commit() << '\n'
        << report::system_details(scale)
        << (browser ? browser->viewer : "Viewer: command line (no drawing)\n");
    out << "\nData files\n";
    data(out, f, browser);
    out << "\nErrors and warnings this run\n" << report::recent_problems()
        << "\nLast crash\n" << report::last_crash(report::crash_folder());
    return {report::privacy(f.dat.parent_path()), out.str()};
}

ProblemReport problem_report(const ReportFiles& files, unsigned scale) { return make_problem_report(files, scale, nullptr); }

} // namespace castlemist::ui::shell
