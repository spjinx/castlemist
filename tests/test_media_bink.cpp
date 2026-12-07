/// @file
/// @brief bink_interop.h: the declared Bink 2.7 interface, with and without the DLL.
///
/// Including the header compiles its static_asserts (movie-handle size, every
/// field offset the player reads, and the arity of each sound registrar). The
/// first test pins the export inventory and flag values with no data at all.
/// The runtime tests go through the player's own loader (castlemist::vid), so
/// they find the DLL exactly where the app does: GW2_BINK_DLL, next to the
/// executable, or dumps/binaries/. They skip only when no DLL exists at any of
/// those paths; a DLL that exists but is unusable fails.
///
/// In the data-free gate the loader searches nothing after GW2_BINK_DLL (which the
/// gate clears), for every case in this process: see no_runtime_search_in_data_free.
/// The cases about the search itself never use the default roots; each gets its own
/// empty folder (IsolatedRoot), so a real runtime elsewhere on disk cannot answer them.

#include "test_framework.h"

#include "bink_interop.h"
#include "bink_search.h"
#include "castlemist/media/video_player.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>
#include <windows.h>

namespace bink = castlemist::vid::bink;
namespace vid = castlemist::vid;

// Before any case: the data-free gate must not load a runtime found beside the exe, in a
// dumps/ above it or above the working directory. Set once for the whole process, so no
// case (present or future) can reach the default search by forgetting a guard.
CM_TEST_PROCESS_SETUP(no_runtime_search_in_data_free) {
    if (::castlemist::test::gate_data_free()) vid::detail::set_search_roots(std::vector<std::wstring>{});
}

namespace {

const bink::Export* find_export(const char* name) {
    for (const bink::Export& e : bink::kExports) {
        if (std::strcmp(e.name, name) == 0) return &e;
    }
    return nullptr;
}

/// @brief The loaded runtime's module, or SKIP / fail by what the loader found.
HMODULE loaded_runtime() {
    // The loader would also look beside the exe and in dumps/binaries/; the data-free gate must not.
    if (::castlemist::test::gate_data_free())
        SKIP_NO_DATA("no bink2w64.dll found (extract it to dumps/binaries/ or set GW2_BINK_DLL)");
    switch (vid::runtime_state()) {
    case vid::RuntimeState::NotFound:
        SKIP_NO_DATA("no bink2w64.dll found (extract it to dumps/binaries/ or set GW2_BINK_DLL)");
    case vid::RuntimeState::Rejected:
        ::castlemist::test::fail(__FILE__, __LINE__, "bink2w64.dll rejected: " + vid::last_error());
    case vid::RuntimeState::Loaded:
        break;
    }
    HMODULE m = GetModuleHandleW(vid::runtime_path().c_str());
    CHECK(m != nullptr);
    return m;
}

/// @brief Sets (or with nullptr clears) GW2_BINK_DLL for this process and drops
///        the player's cached load, restoring both when it goes out of scope.
class ScopedBinkDllEnv {
public:
    explicit ScopedBinkDllEnv(const wchar_t* value) {
        wchar_t buf[MAX_PATH * 2] = {0};
        const DWORD n = GetEnvironmentVariableW(L"GW2_BINK_DLL", buf, MAX_PATH * 2);
        had_ = n > 0 && n < MAX_PATH * 2;
        if (had_) old_ = buf;
        vid::shutdown();
        SetEnvironmentVariableW(L"GW2_BINK_DLL", value);
    }
    ~ScopedBinkDllEnv() {
        vid::shutdown();
        SetEnvironmentVariableW(L"GW2_BINK_DLL", had_ ? old_.c_str() : nullptr);
    }
    ScopedBinkDllEnv(const ScopedBinkDllEnv&) = delete;
    ScopedBinkDllEnv& operator=(const ScopedBinkDllEnv&) = delete;

private:
    bool had_ = false;
    std::wstring old_;
};

/// A new, empty folder under TEMP that the loader searches instead of its default roots
/// (bink_search.h), removed again with the previous roots restored.
class IsolatedRoot {
public:
    IsolatedRoot() : saved_(vid::detail::search_roots()) {
        wchar_t tmp[MAX_PATH + 1] = {0};
        const DWORD n = GetTempPathW(MAX_PATH + 1, tmp);
        if (n == 0 || n > MAX_PATH) ::castlemist::test::fail(__FILE__, __LINE__, "no TEMP folder");
        dir_ = std::filesystem::path(tmp) /
               ("cm_bink_root_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++serial_));
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
        if (!std::filesystem::create_directories(dir_, ec))
            ::castlemist::test::fail(__FILE__, __LINE__, "could not create " + dir_.string());
        vid::detail::set_search_roots(std::vector<std::wstring>{dir_.wstring()});
    }
    ~IsolatedRoot() {
        vid::detail::set_search_roots(saved_);   // unloads anything loaded from dir_ first
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
    }
    IsolatedRoot(const IsolatedRoot&) = delete;
    IsolatedRoot& operator=(const IsolatedRoot&) = delete;

    const std::filesystem::path& dir() const { return dir_; }

private:
    static inline int serial_ = 0;
    std::optional<std::vector<std::wstring>> saved_;
    std::filesystem::path dir_;
};

/// %SystemRoot%\System32\version.dll: on every Windows install, and no Bink exports.
std::wstring system_version_dll() {
    wchar_t sys[MAX_PATH] = {0};
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) ::castlemist::test::fail(__FILE__, __LINE__, "no system directory");
    return std::wstring(sys) + L"\\version.dll";
}

} // namespace

CM_TEST(bink, interop_declarations) {
    CHECK_EQ(sizeof(bink::Movie), size_t{1744});
    CHECK_EQ(sizeof(bink::TrackPrefix), size_t{8});

    size_t required = 0;
    for (const bink::Export& e : bink::kExports) required += e.required ? 1 : 0;
    CHECK_EQ(std::size(bink::kExports), size_t{23});
    CHECK_EQ(required, size_t{14});

    for (const char* name : {"BinkOpen", "BinkClose", "BinkDoFrame", "BinkNextFrame", "BinkWait", "BinkPause",
                             "BinkCopyToBuffer", "BinkGoto", "BinkGetError", "BinkSetSoundSystem",
                             "BinkSetSoundTrack", "BinkSetVolume", "BinkSetWillLoop", "BinkGetTrackID"}) {
        const bink::Export* e = find_export(name);
        CHECK(e != nullptr);
        CHECK(e->required);
    }
    for (const char* name : {"BinkSetSoundSystem2", "BinkOpenWaveOut", "BinkOpenDirectSound", "BinkOpenXAudio2",
                             "BinkGetTrackType", "BinkGetTrackMaxSize", "BinkOpenTrack", "BinkCloseTrack",
                             "BinkFreeGlobals"}) {
        const bink::Export* e = find_export(name);
        CHECK(e != nullptr);
        CHECK_FALSE(e->required);
    }
    // Playback never turns sound on or off, so no runtime is rejected for lacking it.
    CHECK(find_export("BinkSetSoundOnOff") == nullptr);

    // The same arity rules the header static_asserts, stated where a reader of
    // the test suite will see them: XAudio2 only through the two-argument registrar.
    CHECK((std::is_invocable_v<bink::PFN_BinkSetSoundSystem2, bink::PFN_BinkOpenXAudio2, uintptr_t, uintptr_t>));
    CHECK_FALSE((std::is_invocable_v<bink::PFN_BinkSetSoundSystem, bink::PFN_BinkOpenXAudio2, uintptr_t>));
    CHECK((std::is_invocable_v<bink::PFN_BinkSetSoundSystem, bink::PFN_BinkOpenDirectSound, uintptr_t>));
    CHECK((std::is_invocable_v<bink::PFN_BinkSetSoundSystem, bink::PFN_BinkOpenWaveOut, uintptr_t>));

    CHECK_EQ(bink::kOpenFromMemory, 0x04000000u);
    CHECK_EQ(bink::kOpenSoundTrack, 0x00004000u);
    CHECK_EQ(bink::kOpenAlpha, 0x00100000u);
    CHECK_EQ(bink::kSurface32BGRx, 3u);
    CHECK_EQ(bink::kSurface32BGRA, 5u);
}

// Compatibility: whatever runtime the loader picks must carry every required
// export. A missing optional export is reported and only disables its feature.
CM_TEST(bink, runtime_exports_resolve) {
    HMODULE dll = loaded_runtime();
    for (const bink::Export& e : bink::kExports) {
        const bool found = GetProcAddress(dll, e.name) != nullptr;
        if (e.required) {
            CHECK(found);
        } else if (!found) {
            std::printf("  optional export %s absent (its feature is disabled)\n", e.name);
        }
    }
}

// The runtime GW2 ships today has the whole inventory, including every sound
// back-end; a regression there would silently cost audio.
CM_TEST(bink, runtime_2_7p_has_full_inventory) {
    HMODULE dll = loaded_runtime();
    if (vid::runtime_version() != bink::kTrackPrefixRuntime) SKIP("loaded runtime is not 2.7p/1.3009");
    for (const bink::Export& e : bink::kExports) {
        if (GetProcAddress(dll, e.name) == nullptr) std::printf("  missing export %s\n", e.name);
        CHECK(GetProcAddress(dll, e.name) != nullptr);
    }
}

// A configured DLL that is not a Bink runtime is rejected, not mistaken for an
// absent one. version.dll is on every Windows install and has no Bink exports.
CM_TEST(bink, configured_non_bink_dll_is_rejected) {
    IsolatedRoot root;
    const std::wstring path = system_version_dll();
    ScopedBinkDllEnv env(path.c_str());
    CHECK(vid::runtime_state() == vid::RuntimeState::Rejected);
    CHECK_FALSE(vid::runtime_available());
    CHECK_EQ(vid::last_error(), std::string("bink2w64.dll is missing the export BinkOpen"));
    CHECK(vid::runtime_path().empty());
}

// A GW2_BINK_DLL path with no file behind it is absent, not a bad runtime. The search
// then carries on to its roots; here that is one empty folder, so nothing is found.
CM_TEST(bink, configured_missing_dll_is_absent_not_rejected) {
    IsolatedRoot root;
    const std::wstring missing = (root.dir() / L"no-such-dir" / L"bink2w64.dll").wstring();
    ScopedBinkDllEnv env(missing.c_str());
    CHECK(vid::runtime_state() == vid::RuntimeState::NotFound);
    CHECK_FALSE(vid::runtime_available());
    CHECK(vid::runtime_path().empty());
}

// ...and when a root does hold a file, the search reaches it past the missing configured
// path. The file is a stand-in, version.dll copied in as dumps\binaries\bink2w64.dll, so
// no Bink runtime is involved: reaching it shows as Rejected for the missing BinkOpen.
CM_TEST(bink, configured_missing_dll_falls_back_to_a_search_root) {
    IsolatedRoot root;
    const std::filesystem::path bin = root.dir() / L"dumps" / L"binaries";
    std::error_code ec;
    std::filesystem::create_directories(bin, ec);
    CHECK(!ec);
    CHECK(CopyFileW(system_version_dll().c_str(), (bin / L"bink2w64.dll").c_str(), TRUE) != 0);
    const std::wstring missing = (root.dir() / L"no-such-dir" / L"bink2w64.dll").wstring();
    ScopedBinkDllEnv env(missing.c_str());
    CHECK(vid::runtime_state() == vid::RuntimeState::Rejected);
    CHECK_EQ(vid::last_error(), std::string("bink2w64.dll is missing the export BinkOpen"));
}

// The process setup above: in the data-free gate the loader has no roots at all, so with
// GW2_BINK_DLL cleared nothing is found; anywhere else it keeps its default roots.
CM_TEST(bink, data_free_gate_searches_no_roots) {
    const auto& roots = vid::detail::search_roots();
    if (!::castlemist::test::gate_data_free()) {
        CHECK_FALSE(roots.has_value());
        return;
    }
    CHECK(roots.has_value() && roots->empty());
    ScopedBinkDllEnv env(nullptr);
    CHECK(vid::runtime_state() == vid::RuntimeState::NotFound);
}
