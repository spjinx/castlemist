/// @file
/// @brief A child process for the index builder's abrupt-exit tests (review R20 #14).
///
/// The parent (test_db_index_builder.cpp) starts this, waits for it to write @p signal,
/// and kills it with TerminateProcess: no destructor, no SQLite close, no cleanup --
/// what a crash or a killed process leaves.
///
///   cm_index_child build <dat> <db> <step> <signal>
///       Builds <db> from <dat> (one row per batch, one thread). At <step> -- a stop step
///       of BuildTestHooks ("batch_committed", "before_rename", ...) -- writes <signal>
///       and sleeps forever, holding the destination lock and the archive pin.
///   cm_index_child hotjournal <db> <signal>
///       Opens <db> (rollback journal), starts a large write transaction with a tiny page
///       cache so changed pages reach the database file before commit, then writes
///       <signal> and sleeps forever: killed, it leaves a hot -journal.

#include "castlemist/db/index_builder.h"

#include "sqlite3.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

namespace {

[[noreturn]] void signal_and_wait(const char* path) {
    {
        std::ofstream(path, std::ios::binary) << "ready";
    }
    for (;;) Sleep(INFINITE);
}

int build(const char* dat, const char* db, const char* step, const char* signal) {
    castlemist::db::BuildTestHooks h;
    h.batch_rows = 1;
    const std::string at = step;
    h.stop = [&](const char* s) {
        if (at == s) signal_and_wait(signal);
        return false;
    };
    castlemist::db::BuildOptions o;
    o.dat_path = dat;
    o.db_path = db;
    o.threads = 1;
    o.hooks = &h;
    const castlemist::db::BuildResult r = castlemist::db::build_index(o, nullptr, nullptr);
    std::fprintf(stderr, "cm_index_child: build ended without reaching %s: %s %s\n", step,
                 castlemist::db::to_string(r.outcome), r.message.c_str());
    return 1;
}

int hotjournal(const char* db, const char* signal) {
    sqlite3* c = nullptr;
    if (sqlite3_open_v2(db, &c, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK) return 2;
    const char* sql =
        "PRAGMA journal_mode=DELETE; PRAGMA cache_size=2; PRAGMA cache_spill=ON;"
        "BEGIN;"
        "UPDATE chunks SET struct_variant = hex(randomblob(2000));"
        "INSERT INTO meta(key, value) VALUES('uncommitted', hex(randomblob(20000)));";
    char* msg = nullptr;
    if (sqlite3_exec(c, sql, nullptr, nullptr, &msg) != SQLITE_OK) {
        std::fprintf(stderr, "cm_index_child: %s\n", msg ? msg : "sqlite error");
        return 3;
    }
    signal_and_wait(signal);
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 6 && std::strcmp(argv[1], "build") == 0) return build(argv[2], argv[3], argv[4], argv[5]);
    if (argc == 4 && std::strcmp(argv[1], "hotjournal") == 0) return hotjournal(argv[2], argv[3]);
    std::fprintf(stderr, "usage: cm_index_child build <dat> <db> <step> <signal> | hotjournal <db> <signal>\n");
    return 64;
}
