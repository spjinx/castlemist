// gw2index -- fast, resumable, multithreaded indexer for a GW2 .dat archive.
//
// For every MFT entry it records: baseId, all fileIds, the raw MFT header (offset,
// size, compression flag, CRC, MFT-declared uncompressed size), the *verified*
// compression truth (some entries are flagged compressed but are not), the sizes
// before/after CRC32-strip and decompression, the sniffed type/container, and -- for
// packfiles -- the list of chunks (fourcc + version + the template struct variant that
// applies). No raw file data is stored. Output is a queryable SQLite database. With
// --template it also fills the clue tables: each model's material slots and textures and
// the models each map places (index_builder.h ClueReader), which the app's name guesses
// read.
//
// Resumable: each entry's fingerprint (offset|size|crc|flag) is stored; a re-run skips
// unchanged entries and only re-processes patched/new ones.
//
// The indexer itself lives in castlemist::db::build_index so the app can run it too
// (File > Build Index DB...). This is the command-line face of it -- argument
// parsing and progress printing, nothing more.
//
// The build runs in "<index.db>.working" and replaces <index.db> only once the new
// generation is complete and durable (index_builder.h). Running the same command again
// is the recovery path for everything: it resumes a cancelled or failed build, publishes
// a complete one whose publication was interrupted or blocked, and upgrades an index
// built before generations were stamped (only rows whose MFT fingerprint changed are
// re-read).
//
// Usage: gw2index --dat <path> --out <index.db> [--template <gw2_packfile.json>]
//                 [--threads N] [--full] [--replace-damaged]
//        gw2index --help   (the same as JSON, from castlemist/core/cli_reference.h)
//   --full            ignores fingerprints, re-reads every entry
//   --replace-damaged  allows replacing an --out that SQLite reports as corrupt (never
//                      a file that is not a SQLite database)
//
// Exit codes: 0 published, 1 failed, 2 usage, 3 complete but not yet published (the
// index is in use: close it and run again), 4 cancelled (Ctrl+C; resumable), 5 the
// index was replaced but could not be read back (run again to re-verify).

#include "castlemist/core/cli_reference.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/extract/name_guess.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

std::atomic<bool> g_cancel{false};

#ifdef _WIN32
BOOL WINAPI on_ctrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        g_cancel.store(true);  // the build commits what it has and stops
        return TRUE;
    }
    return FALSE;
}
#endif

// Argument @p i in UTF-8 (T09b-F12): argv is in the ANSI code page on Windows, which cannot hold
// every file name and is not what SQLite expects, so --out is read from the wide command line.
std::string utf8_arg(int i, char** argv) {
#ifdef _WIN32
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    std::string out;
    if (w && i < n) {
        const int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
        if (len > 0) {
            out.resize(static_cast<size_t>(len) - 1);
            WideCharToMultiByte(CP_UTF8, 0, w[i], -1, out.data(), len, nullptr, nullptr);
        }
    }
    if (w) LocalFree(w);
    if (w && i < n) return out;
#endif
    return argv[i];
}

} // namespace

int main(int argc, char** argv) {
    castlemist::db::BuildOptions opt;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() { return (i + 1 < argc) ? std::string(argv[++i]) : std::string(); };
        if (a == "--dat") opt.dat_path = next();
        else if (a == "--out") opt.db_path = (i + 1 < argc) ? utf8_arg(++i, argv) : std::string();
        else if (a == "--template") opt.template_path = next();
        else if (a == "--threads") opt.threads = std::atoi(next().c_str());
        else if (a == "--full") opt.full = true;
        else if (a == "--replace-damaged") opt.replace_damaged = true;
        else if (a == "--help" || a == "-h") {
            // The command-line reference's entry for this program (castlemist/core/cli_reference.h),
            // as JSON on stdout, the shape gw2dat_cli --help has.
            const castlemist::cli::Command* c = castlemist::cli::find_command("gw2index", "");
            std::printf("{\"ok\":true,\"usage\":\"gw2index %s\",\"commands\":%s}\n",
                        c ? castlemist::cli::synopsis(*c).c_str() : "",
                        castlemist::cli::commands_json("gw2index").c_str());
            return 0;
        }
        else {
            std::fprintf(stderr, "gw2index: unknown argument %s\n", a.c_str());
            return 2;
        }
    }
    // The clue tables (model textures, map props) for the app's name guesses; they need
    // the struct template, so without --template the index has none.
    opt.clues = castlemist::extract::read_index_clues;
    opt.clue_revision = castlemist::extract::kIndexClueRevision;
    opt.clue_kinds = castlemist::extract::index_clue_kinds();
    if (opt.dat_path.empty() || opt.db_path.empty()) {
        std::fprintf(stderr, "usage: gw2index --dat <path> --out <index.db> [--template j] [--threads N] [--full] "
                             "[--replace-damaged]\n");
        return 2;
    }

    bool announced = false;
    auto last_phase = castlemist::db::BuildPhase::Reading;
    auto on_progress = [&](const castlemist::db::BuildProgress& p) {
        using castlemist::db::BuildPhase;
        if (p.loading_mft) { std::fprintf(stderr, "loading MFT from %s ...\n", opt.dat_path.c_str()); return; }
        if (!announced) { std::fprintf(stderr, "MFT entries: %zu\n", p.total); announced = true; }
        if (p.phase == BuildPhase::Preparing) { std::fprintf(stderr, "  preparing the working index\n"); return; }
        if (p.publishing) {
            // Once per phase: Checking reports every few thousand rows.
            if (p.phase == last_phase) return;
            last_phase = p.phase;
            const char* what = p.phase == BuildPhase::Checking     ? "checking every row and file id"
                               : p.phase == BuildPhase::Finalizing ? "finalizing the working index"
                                                                   : "publishing";
            std::fprintf(stderr, "  %s (%zu rows written this run)\n", what, p.written);
            return;
        }
        std::fprintf(stderr, "  ...%zu written (processed %zu, skipped %zu of %zu; %.0f%% of the work)\n",
                     p.written, p.processed, p.skipped, p.total,
                     p.work_total ? 100.0 * static_cast<double>(p.work) / static_cast<double>(p.work_total) : 100.0);
    };

#ifdef _WIN32
    // Ctrl+C is the resumable cancel the usage advertises; without the handler it would
    // kill the process instead (still safe: the published index is untouched).
    if (!SetConsoleCtrlHandler(on_ctrl, TRUE))
        std::fprintf(stderr, "gw2index: Ctrl+C will not cancel cleanly (Windows error %lu)\n", GetLastError());
#endif
    const castlemist::db::BuildResult r = castlemist::db::build_index(opt, on_progress, &g_cancel);
    switch (r.outcome) {
    case castlemist::db::BuildOutcome::Completed:
        std::fprintf(stderr, "done -> %s\n", opt.db_path.c_str());
        return 0;
    case castlemist::db::BuildOutcome::Cancelled:
        std::fprintf(stderr, "gw2index: cancelled. %s\n", r.message.c_str());
        return 4;
    case castlemist::db::BuildOutcome::PendingPromotion:
        std::fprintf(stderr, "gw2index: not published. %s\n", r.message.c_str());
        return 3;
    case castlemist::db::BuildOutcome::ReplacedUnverified:
        std::fprintf(stderr, "gw2index: %s\n", r.message.c_str());
        return 5;
    case castlemist::db::BuildOutcome::Failed:
        break;
    }
    std::fprintf(stderr, "gw2index: %s\n", r.message.c_str());
    return 1;
}
