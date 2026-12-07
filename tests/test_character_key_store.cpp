/// @file
/// @brief Tests for the plain-JSON GW2 API key store (key_store.h).

#include "test_framework.h"

#include "castlemist/character/key_store.h"
#include "castlemist/core/write_atomic.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>

using namespace castlemist::character;
namespace fs = std::filesystem;

namespace {

// A fresh, empty scratch directory per test.
fs::path scratch(const char* test) {
    fs::path d = fs::temp_directory_path() / (std::string("cm_test_keys_") + test);
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

void write_text(const fs::path& p, const std::string& text) {
    std::ofstream f(p, std::ios::binary);
    f << text;
}

std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

} // namespace

CM_TEST(key_store, missing_file_loads_empty) {
    fs::path d = scratch("missing");
    KeyStore ks;
    std::string err;
    CHECK(ks.load(d / "api_keys.json", &err));
    CHECK(ks.list().empty());
}

CM_TEST(key_store, round_trip) {
    fs::path f = scratch("round_trip") / "api_keys.json";
    KeyStore ks;
    ks.add("Main", "AAAA");
    ks.add("Alt", "BBBB");
    std::string err;
    CHECK(ks.save(f, &err));

    KeyStore back;
    CHECK(back.load(f, &err));
    CHECK_EQ(back.list().size(), size_t{2});
    CHECK_EQ(back.list()[0].name, std::string("Main"));
    CHECK_EQ(back.list()[0].key, std::string("AAAA"));
    CHECK_EQ(back.list()[1].name, std::string("Alt"));
    CHECK_EQ(back.list()[1].key, std::string("BBBB"));
}

CM_TEST(key_store, add_same_name_replaces) {
    KeyStore ks;
    ks.add("Main", "A");
    ks.add("Main", "B");
    CHECK_EQ(ks.list().size(), size_t{1});
    CHECK(ks.get("Main") != nullptr);
    CHECK_EQ(ks.get("Main")->key, std::string("B"));
}

CM_TEST(key_store, rename_and_remove) {
    KeyStore ks;
    ks.add("Main", "A");
    ks.add("Alt", "B");
    CHECK_FALSE(ks.rename("Main", "Alt"));  // target exists
    CHECK_FALSE(ks.rename("Nope", "X"));    // source missing
    CHECK(ks.remove("Alt"));
    CHECK(ks.rename("Main", "Alt"));
    CHECK(ks.get("Main") == nullptr);
    CHECK_EQ(ks.get("Alt")->key, std::string("A"));
    CHECK_FALSE(ks.remove("nope"));
}

CM_TEST(key_store, malformed_file_is_error_and_untouched) {
    fs::path f = scratch("malformed") / "api_keys.json";
    write_text(f, "{\"keys\": [");
    KeyStore ks;
    ks.add("Keep", "K");
    std::string err;
    CHECK_FALSE(ks.load(f, &err));
    CHECK(!err.empty());
    CHECK_EQ(read_text(f), std::string("{\"keys\": ["));
    CHECK(ks.get("Keep") != nullptr);  // store unchanged by a failed load
}

CM_TEST(key_store, root_found_from_nested_dir) {
    fs::path root = scratch("root_nested");
    write_text(root / "CMakeLists.txt", "cmake_minimum_required(VERSION 3.25)\nproject(castlemist\n  VERSION 1.0)\n");
    fs::path bin = root / "build" / "debug" / "bin";
    fs::create_directories(bin);
    CHECK_EQ(find_castlemist_root(bin).string(), root.string());
}

CM_TEST(key_store, root_falls_back_to_start_dir) {
    fs::path d = scratch("root_fallback") / "a" / "b";
    fs::create_directories(d);
    write_text(d.parent_path() / "CMakeLists.txt", "project(something_else)\n");
    CHECK_EQ(find_castlemist_root(d).string(), d.string());
}

// T09b-F05: a save that fails part way (injected through the shared writer's test seam) leaves the
// previous file exactly as it was and no temporary file beside it; it used to be truncated first.
// Synthetic keys only.
CM_TEST(key_store, failed_save_keeps_the_previous_file) {
    using castlemist::core::AtomicStep;
    fs::path d = scratch("failed_save");
    fs::path f = d / "api_keys.json";
    KeyStore ks;
    ks.add("Synthetic", "TEST-KEY-0000-AAAA");
    std::string err;
    CHECK(ks.save(f, &err));
    const std::string before = read_text(f);
    ks.add("Second", "TEST-KEY-1111-BBBB");
    for (AtomicStep step : {AtomicStep::Write, AtomicStep::Flush, AtomicStep::Replace}) {
        castlemist::core::set_write_atomic_fault_hook([step](AtomicStep s, const std::string&) -> unsigned long {
            return s == step ? 112ul : 0ul;   // ERROR_DISK_FULL
        });
        err.clear();
        const bool ok = ks.save(f, &err);
        castlemist::core::set_write_atomic_fault_hook(nullptr);
        CHECK_FALSE(ok);
        CHECK(err.find("api_keys.json") != std::string::npos);
        CHECK_EQ(read_text(f), before);
        size_t entries = 0;
        for (const auto& e : fs::directory_iterator(d)) entries += e.path().filename() == "api_keys.json" ? 0 : 1;
        CHECK_EQ(entries, size_t{0});
    }
    CHECK(ks.save(f, &err));   // and once the fault is gone, the new list is saved whole
    KeyStore back;
    CHECK(back.load(f, &err));
    CHECK_EQ(back.list().size(), size_t{2});
}

namespace {

// The current user's SID as a string ("S-1-5-21-..."), or empty.
std::wstring current_user_sid() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return {};
    DWORD n = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &n);
    std::vector<unsigned char> buf(n);
    std::wstring out;
    if (n && GetTokenInformation(tok, TokenUser, buf.data(), n, &n)) {
        LPWSTR s = nullptr;
        if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &s)) {
            out = s;
            LocalFree(s);
        }
    }
    CloseHandle(tok);
    return out;
}

// @p f's DACL in SDDL ("D:P(A;;FA;;;S-...)"), or empty. The AI (auto-inherited) control flag is left
// out: SetSecurityInfo sets it, and it changes neither the entries nor the protection.
std::wstring dacl_sddl_raw(const fs::path& f);
std::wstring dacl_sddl(const fs::path& f) {
    std::wstring s = dacl_sddl_raw(f);
    const size_t open = s.find(L'(');
    const size_t ai = s.find(L"AI");
    if (ai != std::wstring::npos && ai < open) s.erase(ai, 2);
    return s;
}
std::wstring dacl_sddl_raw(const fs::path& f) {
    DWORD n = 0;
    GetFileSecurityW(f.c_str(), DACL_SECURITY_INFORMATION, nullptr, 0, &n);
    std::vector<unsigned char> sd(n);
    if (!n || !GetFileSecurityW(f.c_str(), DACL_SECURITY_INFORMATION, sd.data(), n, &n)) return {};
    LPWSTR s = nullptr;
    if (!ConvertSecurityDescriptorToStringSecurityDescriptorW(sd.data(), SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &s,
                                                              nullptr))
        return {};
    std::wstring out = s;
    LocalFree(s);
    return out;
}

bool set_dacl(const fs::path& f, const std::wstring& sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    const bool ok = SetFileSecurityW(f.c_str(), DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, sd) != 0;
    LocalFree(sd);
    return ok;
}

} // namespace

// R10: a key file the user locked down (an explicit, protected DACL: only themselves and SYSTEM)
// keeps exactly that DACL across a save; the atomic replacement used to arrive with the folder's
// inherited defaults. The plain writer, without keep_security, is the control: it does lose it, so
// the check can tell the two apart. Synthetic keys only.
CM_TEST(key_store, save_keeps_a_restrictive_dacl) {
    const fs::path d = scratch("dacl");
    const fs::path f = d / "api_keys.json", control = d / "control.json";
    const std::wstring sid = current_user_sid();
    CHECK(!sid.empty());
    if (sid.empty()) return;
    const std::wstring locked = L"D:P(A;;FA;;;" + sid + L")(A;;FA;;;SY)";
    KeyStore ks;
    ks.add("Synthetic", "TEST-KEY-0000-AAAA");
    std::string err;
    CHECK(ks.save(f, &err));
    write_text(control, "{}");
    CHECK(set_dacl(f, locked));
    CHECK(set_dacl(control, locked));
    const std::wstring before = dacl_sddl(f);
    CHECK(before.rfind(L"D:P", 0) == 0);
    CHECK(before == dacl_sddl(control));

    ks.add("Second", "TEST-KEY-1111-BBBB");
    CHECK(ks.save(f, &err));
    CHECK(dacl_sddl(f) == before);   // same entries, still protected
    KeyStore back;
    CHECK(back.load(f, &err));
    CHECK_EQ(back.list().size(), size_t{2});

    std::string why;
    CHECK(castlemist::core::write_atomic(control, std::string_view("{\"keys\":[]}\n"), why));
    CHECK(dacl_sddl(control) != before);   // the control: replaced under the folder's defaults

    // A save that creates the file (nothing to keep) still works.
    const fs::path fresh = d / "fresh.json";
    CHECK(ks.save(fresh, &err));
    CHECK(fs::exists(fresh));
}
