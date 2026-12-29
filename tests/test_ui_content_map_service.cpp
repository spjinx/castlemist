/// @file
/// @brief Tests for the shared content-map service's guards (content_map_service.cpp):
///        when the map may be reported ready, and when a rebuild may discard it.

#include "test_framework.h"

#include "detail/app_state.h"

#include "castlemist/format/content_map.h"
#include <filesystem>
#include <fstream>
#include <string_view>

using namespace castlemist::ui;

CM_TEST(cmap_service, building_wins_over_built) {
    // During a build's finalize the map already reports built(); readers must still wait.
    CHECK(ensure_precheck(true, true) == CmapEnsure::Building);
    CHECK(ensure_precheck(false, true) == CmapEnsure::Ready);
    CHECK(!ensure_precheck(false, false).has_value());
}

CM_TEST(cmap_service, rebuild_refuses_without_dat_or_index) {
    CHECK(rebuild_precheck(false, 0, false, true) == CmapEnsure::NeedDat);
    CHECK(rebuild_precheck(false, 0, true, false) == CmapEnsure::NeedIndex);
}

CM_TEST(cmap_service, rebuild_refuses_while_read_or_building) {
    CHECK(rebuild_precheck(false, 1, true, true) == CmapEnsure::InUse);
    CHECK(rebuild_precheck(true, 0, true, true) == CmapEnsure::Building);
}

CM_TEST(cmap_service, rebuild_allowed_when_idle_with_sources) {
    CHECK(!rebuild_precheck(false, 0, true, true).has_value());
}

CM_TEST(cmap_service, reader_count_tracks_acquire_release) {
    CHECK_EQ(content_map_readers(), 0);
    acquire_content_map_reader();
    CHECK_EQ(content_map_readers(), 1);
    CHECK(rebuild_precheck(false, content_map_readers(), true, true) == CmapEnsure::InUse);
    release_content_map_reader();
    CHECK_EQ(content_map_readers(), 0);
}

CM_TEST(cmap_service, a_map_is_built_by_itself_once_per_archive) {
    CHECK(renewal_due(true, true, "rev1", ""));
    CHECK_FALSE(renewal_due(true, true, "rev1", "rev1"));   // it failed: not again
    CHECK(renewal_due(true, true, "rev2", "rev1"));         // another Gw2.dat
    CHECK_FALSE(renewal_due(false, true, "", ""));
    CHECK_FALSE(renewal_due(true, false, "rev1", ""));      // no index: when one opens
}

CM_TEST(cmap_service, the_status_bar_says_why_a_map_is_built) {
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / ("cm_test_map_line_" + std::to_string(GetCurrentProcessId()) + ".bin");
    std::filesystem::remove(file);
    const std::wstring first = renewal_line(file.wstring());   // no file: a new folder, or a rebuild that was cut off
    CHECK(first.find(L"again") == std::wstring::npos);
    std::ofstream(file, std::ios::binary) << "GCGN and the rest of a map of 0.6.2";
    const std::wstring old = renewal_line(file.wstring());
    CHECK(old.find(L"this version") != std::wstring::npos);
    // One of the game before its last update: it can be read, but not for this archive.
    castlemist::cmap::set_revision("rev1");
    CHECK(castlemist::cmap::save(file.wstring()));
    CHECK_FALSE(castlemist::cmap::load(file.wstring(), "rev2"));
    CHECK_FALSE(castlemist::cmap::other_layout(file.wstring()));
    const std::wstring other = renewal_line(file.wstring());
    CHECK(other.find(L"game's new files") != std::wstring::npos);
    castlemist::cmap::clear();
    std::filesystem::remove(file);
}

CM_TEST(cmap_service, a_start_that_finds_no_map_keeps_who_waits) {
    HWND w = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    CHECK(w != nullptr);
    const auto told = [&] {
        MSG m;
        return PeekMessageW(&m, w, WM_APP_CMAP_DONE, WM_APP_CMAP_DONE, PM_REMOVE) != 0;
    };
    castlemist::cmap::clear();
    CHECK(begin_content_map_load());
    CHECK(ensure_content_map(w) == CmapEnsure::Building);   // What's new, opened during the start
    release_content_map_waiters();                          // still loading
    CHECK_FALSE(told());
    end_content_map_load();                                 // there was no map to load
    CHECK_FALSE(told());                                    // a build may come
    release_content_map_waiters();                          // none did
    CHECK(told());
    DestroyWindow(w);
}

CM_TEST(cmap_service, a_map_of_another_version_is_told_by_its_first_bytes) {
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / ("cm_test_old_map_" + std::to_string(GetCurrentProcessId()) + ".bin");
    std::filesystem::remove(file);
    const auto write = [&](std::string_view bytes) {
        std::ofstream(file, std::ios::binary | std::ios::trunc).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    CHECK_FALSE(castlemist::cmap::other_layout(file.wstring()));   // no file
    write("GCGN and the rest of a map of 0.6.2");
    CHECK(castlemist::cmap::other_layout(file.wstring()));
    CHECK_FALSE(castlemist::cmap::load(file.wstring()));
    write("GC");
    CHECK(castlemist::cmap::other_layout(file.wstring()));
    CHECK(castlemist::cmap::save(file.wstring()));   // as a build here writes it
    CHECK_FALSE(castlemist::cmap::other_layout(file.wstring()));
    std::filesystem::remove(file);
}
