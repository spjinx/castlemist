/// @file
/// @brief Tests for the protected API key store (key_vault.h, KEY1): DPAPI round trip, a damaged
///        store, the migration from a plain api_keys.json, the opt-in plain mode, --key-name and
///        the restrictive DACL.
///
/// Synthetic keys only, in folders under the build tree (CM_TEST_SCRATCH_DIR); every path is
/// given through key_paths_in(), the test seam, so the real %APPDATA%\castlemist and any real
/// api_keys.json are never touched.

#include "test_framework.h"

#include "castlemist/character/key_source.h"
#include "castlemist/character/key_store.h"
#include "castlemist/character/key_vault.h"
#include "castlemist/core/write_atomic.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <atomic>
#include <thread>
#include <chrono>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <sddl.h>
#include <wincrypt.h>

using namespace castlemist::character;
namespace fs = std::filesystem;

namespace {

const char* const kPlainJson =
    "{\n  \"keys\": [\n    {\"name\": \"Main\", \"key\": \"SYNTHETIC-KEY-0000-AAAA\"},\n"
    "    {\"name\": \"Alt\", \"key\": \"SYNTHETIC-KEY-1111-BBBB\"}\n  ]\n}\n";

// A fresh, empty folder under the build tree per test.
fs::path scratch(const char* test) {
    fs::path d = fs::path(CM_TEST_SCRATCH_DIR) / "key_vault" / test;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

void write_bytes(const fs::path& p, const std::string& bytes) {
    std::ofstream f(p, std::ios::binary);
    f << bytes;
}

std::string read_bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// The names in @p d, sorted: shows that nothing else (a .bak, a temporary file) was left.
std::set<std::string> listing(const fs::path& d) {
    std::set<std::string> out;
    for (const auto& e : fs::directory_iterator(d)) out.insert(e.path().filename().string());
    return out;
}

bool has_bak(const fs::path& d) {
    for (const std::string& n : listing(d))
        if (n.find(".bak") != std::string::npos || n.find("backup") != std::string::npos) return true;
    return false;
}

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

// @p f's DACL in SDDL, without the AI (auto-inherited) control flag SetSecurityInfo may add.
std::wstring dacl_sddl(const fs::path& f) {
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
    const size_t open = out.find(L'(');
    const size_t ai = out.find(L"AI");
    if (ai != std::wstring::npos && ai < open) out.erase(ai, 2);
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

// DPAPI round trip: bytes, then a whole store through the file. The file starts with the format
// magic and does not hold any key in clear.
CM_TEST(key_vault, dpapi_round_trip) {
    std::string blob, back, err;
    CHECK(protect_bytes("SYNTHETIC-SECRET", blob, err));
    CHECK(!blob.empty());
    CHECK(blob.find("SYNTHETIC-SECRET") == std::string::npos);
    CHECK(unprotect_bytes(blob, back, err));
    CHECK_EQ(back, std::string("SYNTHETIC-SECRET"));

    const fs::path d = scratch("round_trip");
    const KeyPaths paths = key_paths_in(d, false);
    KeyStore ks;
    ks.add("Main", "SYNTHETIC-KEY-0000-AAAA");
    ks.add("Alt", "SYNTHETIC-KEY-1111-BBBB");
    CHECK(save_keys(ks, paths, &err));
    CHECK(fs::exists(paths.protected_file));
    const std::string raw = read_bytes(paths.protected_file);
    CHECK(raw.rfind("CMKEYS1\n", 0) == 0);
    CHECK(raw.find("SYNTHETIC-KEY") == std::string::npos);
    CHECK(raw.find("Main") == std::string::npos);   // the names are encrypted too
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi"}));   // no temporary file left

    KeyStore loaded;
    CHECK(load_keys(loaded, paths, &err));
    CHECK_EQ(loaded.list().size(), size_t{2});
    CHECK_EQ(loaded.get("Main")->key, std::string("SYNTHETIC-KEY-0000-AAAA"));
    CHECK_EQ(loaded.get("Alt")->key, std::string("SYNTHETIC-KEY-1111-BBBB"));

    // A save creates a missing folder (first use of %APPDATA%\castlemist).
    const KeyPaths nested = key_paths_in(d / "a" / "b", false);
    CHECK(save_keys(ks, nested, &err));
    CHECK(load_keys(loaded, nested, &err));
    CHECK_EQ(loaded.list().size(), size_t{2});

    // Another entropy (another program as the same user) does not decrypt it.
    DATA_BLOB in{static_cast<DWORD>(raw.size() - 8), reinterpret_cast<BYTE*>(const_cast<char*>(raw.data() + 8))};
    DATA_BLOB out{};
    CHECK_FALSE(CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out));
}

// A tampered, truncated or foreign store fails to load with a message that says so, and nothing
// replaces it: not a load, not the migration (a plain file is present), not --key-name.
CM_TEST(key_vault, damaged_store_fails_clearly_and_is_kept) {
    const fs::path d = scratch("damaged");
    const KeyPaths paths = key_paths_in(d, false);
    KeyStore ks;
    ks.add("Main", "SYNTHETIC-KEY-0000-AAAA");
    std::string err;
    CHECK(save_keys(ks, paths, &err));
    write_bytes(paths.plain_file, kPlainJson);   // a plain file that the migration could take
    std::string good = read_bytes(paths.protected_file);

    std::string tampered = good;
    tampered[tampered.size() / 2] = static_cast<char>(tampered[tampered.size() / 2] ^ 0x5A);
    const std::vector<std::pair<std::string, std::string>> cases = {
        {tampered, "cannot be decrypted"},
        {good.substr(0, 40), "cannot be decrypted"},
        {std::string(), "not a castlemist protected key store"},
        {"{\"keys\":[]}", "not a castlemist protected key store"},
    };
    for (const auto& [bytes, want] : cases) {
        write_bytes(paths.protected_file, bytes);
        KeyStore keep;
        keep.add("Keep", "K");
        err.clear();
        CHECK_FALSE(load_keys(keep, paths, &err));
        CHECK(err.find(want) != std::string::npos);
        CHECK(err.find("api_keys.dpapi") != std::string::npos);
        CHECK(err.find("left as it is") != std::string::npos);
        CHECK(keep.get("Keep") != nullptr);   // the store is unchanged by a failed load

        CHECK(key_store_state(paths) == KeyStoreState::Protected);
        const ImportResult r = import_plain_keys(paths);
        CHECK(r.outcome == ImportResult::Outcome::NotNeeded);
        CHECK_FALSE(plain_file_left_over(paths));   // nobody is asked to delete the plain file
        std::string kerr;
        CHECK_FALSE(saved_key("Main", paths, kerr).has_value());
        CHECK(kerr.find("api_keys.dpapi") != std::string::npos);
        CHECK_FALSE(delete_plain_key_file(paths, &kerr));

        CHECK_EQ(read_bytes(paths.protected_file), bytes);   // never overwritten
        CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    }
    CHECK_FALSE(has_bak(d));
}

// Migration, the user agrees: the keys are imported and read back, the plain file is kept until
// delete_plain_key_file, which removes it and makes no copy of it.
CM_TEST(key_vault, migration_imports_then_deletes_after_confirmation) {
    const fs::path d = scratch("migrate_yes");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    CHECK(key_store_state(paths) == KeyStoreState::MigrationPending);

    const ImportResult r = import_plain_keys(paths);
    CHECK(r.outcome == ImportResult::Outcome::Imported);
    CHECK_EQ(r.keys, size_t{2});
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));   // only read
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi", "api_keys.json"}));
    KeyStore back;
    std::string err;
    CHECK(load_keys(back, paths, &err));
    CHECK_EQ(back.list().size(), size_t{2});
    CHECK_EQ(back.get("Alt")->key, std::string("SYNTHETIC-KEY-1111-BBBB"));
    const std::string notice = key_migration_notice(paths, r, "HINT");
    CHECK(notice.find("imported 2 API keys") != std::string::npos);
    CHECK(notice.find("HINT") != std::string::npos);
    CHECK(notice.find("SYNTHETIC") == std::string::npos);

    CHECK(plain_file_left_over(paths));   // the UI asks now
    std::vector<std::string> only;
    CHECK(plain_only_key_names(paths, only, &err));
    CHECK(only.empty());
    CHECK(delete_plain_key_file(paths, &err));   // the user said yes
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi"}));   // gone, and no .bak
    CHECK_FALSE(plain_file_left_over(paths));
    CHECK(load_keys(back, paths, &err));
    CHECK_EQ(back.list().size(), size_t{2});
    CHECK(import_plain_keys(paths).outcome == ImportResult::Outcome::NotNeeded);
}

// Migration, the user declines: the protected store is used, the plain file stays exactly as it
// was (bytes and time), is not imported again, and there is never a .bak. A plain file holding a
// key the protected store lacks is never deleted.
CM_TEST(key_vault, migration_decline_leaves_the_plain_file_untouched) {
    const fs::path d = scratch("migrate_no");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    const auto stamp = fs::last_write_time(paths.plain_file);
    CHECK(import_plain_keys(paths).outcome == ImportResult::Outcome::Imported);
    // declined: delete_plain_key_file is not called

    KeyStore ks;
    std::string err;
    CHECK(load_keys(ks, paths, &err));
    ks.add("New", "SYNTHETIC-KEY-2222-CCCC");   // the user keeps working: saves go to the protected store
    CHECK(save_keys(ks, paths, &err));
    CHECK(import_plain_keys(paths).outcome == ImportResult::Outcome::NotNeeded);   // not imported again
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    CHECK(fs::last_write_time(paths.plain_file) == stamp);
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi", "api_keys.json"}));
    const std::string notice = key_migration_notice(paths, ImportResult{}, "HINT");
    CHECK(notice.find("still there") != std::string::npos);

    // The user removes a key the plain file still has: deleting the plain file would lose it.
    CHECK(ks.remove("Alt"));
    CHECK(save_keys(ks, paths, &err));
    std::vector<std::string> only;
    CHECK(plain_only_key_names(paths, only, &err));
    CHECK((only == std::vector<std::string>{"Alt"}));
    err.clear();
    CHECK_FALSE(delete_plain_key_file(paths, &err));
    CHECK(err.find("Alt") != std::string::npos);
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    CHECK_FALSE(has_bak(d));
}

// A plain file that is not a key list is not imported: no store is created, the file is kept.
CM_TEST(key_vault, migration_of_a_bad_plain_file_fails_and_writes_nothing) {
    const fs::path d = scratch("migrate_bad");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, "{\"keys\": [");
    const ImportResult r = import_plain_keys(paths);
    CHECK(r.outcome == ImportResult::Outcome::Failed);
    CHECK(r.error.find("api_keys.json") != std::string::npos);
    CHECK((listing(d) == std::set<std::string>{"api_keys.json"}));
    CHECK_EQ(read_bytes(paths.plain_file), std::string("{\"keys\": ["));
    std::string err;
    CHECK_FALSE(saved_key("Main", paths, err).has_value());
    CHECK(err.find("protected storage") != std::string::npos);
}

// Opt-in plain mode: api_keys.json is the store, as before KEY1; nothing protected is created and
// nothing is migrated or deleted.
CM_TEST(key_vault, opt_in_plain_mode_uses_the_plain_file) {
    const fs::path d = scratch("plain_mode");
    const KeyPaths paths = key_paths_in(d, true);
    CHECK(paths.active() == paths.plain_file);
    write_bytes(paths.plain_file, kPlainJson);
    CHECK(key_store_state(paths) == KeyStoreState::PlainMode);
    CHECK(import_plain_keys(paths).outcome == ImportResult::Outcome::NotNeeded);
    KeyStore ks;
    std::string err;
    CHECK(load_keys(ks, paths, &err));
    CHECK_EQ(ks.list().size(), size_t{2});
    ks.add("New", "SYNTHETIC-KEY-2222-CCCC");
    CHECK(save_keys(ks, paths, &err));
    CHECK(read_bytes(paths.plain_file).find("SYNTHETIC-KEY-2222-CCCC") != std::string::npos);
    CHECK_EQ(saved_key("New", paths, err).value_or(""), std::string("SYNTHETIC-KEY-2222-CCCC"));
    CHECK_FALSE(plain_file_left_over(paths));
    CHECK_FALSE(delete_plain_key_file(paths, &err));
    CHECK(fs::exists(paths.plain_file));
    CHECK((listing(d) == std::set<std::string>{"api_keys.json"}));
}

// The environment switches: CASTLEMIST_KEY_DIR moves both files (the CLI ctest's seam),
// CASTLEMIST_PLAIN_KEYS=1 or the --plain-keys flag opts in. Without them, the protected store is
// under %APPDATA%\castlemist (only the path is computed; nothing there is created or read).
CM_TEST(key_vault, default_paths_follow_the_environment) {
    const fs::path d = scratch("env");
    SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", nullptr);
    SetEnvironmentVariableW(L"CASTLEMIST_PLAIN_KEYS", nullptr);
    const KeyPaths def = default_key_paths();
    CHECK_FALSE(def.plain_mode);
    CHECK(def.protected_file.filename() == "api_keys.dpapi");
    CHECK(def.protected_file.parent_path().filename() == "castlemist");
    CHECK(def.plain_file == default_key_file());
    CHECK(default_key_paths(true).plain_mode);

    SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", d.c_str());
    const KeyPaths seam = default_key_paths();
    CHECK(seam.protected_file == d / "api_keys.dpapi");
    CHECK(seam.plain_file == d / "api_keys.json");
    CHECK_FALSE(seam.plain_mode);
    SetEnvironmentVariableW(L"CASTLEMIST_PLAIN_KEYS", L"1");
    CHECK(default_key_paths().plain_mode);
    SetEnvironmentVariableW(L"CASTLEMIST_PLAIN_KEYS", L"0");
    CHECK_FALSE(default_key_paths().plain_mode);
    SetEnvironmentVariableW(L"CASTLEMIST_PLAIN_KEYS", nullptr);
    SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", nullptr);
    CHECK(listing(d).empty());   // computing paths creates nothing
}

// --key-name: resolve_api_key with the CLI's lookup (saved_key) reads the protected store, after
// importing a plain file; a key changed later in the protected store wins over the stale plain copy.
CM_TEST(key_vault, key_name_reads_the_protected_store) {
    const fs::path d = scratch("key_name");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    std::vector<std::string> notices;
    const auto lookup = [&](const std::string& name, std::string& error) -> std::optional<std::string> {
        std::string notice;
        auto k = saved_key(name, paths, error, &notice);
        notices.push_back(notice);
        return k;
    };
    KeyFlags flags;
    flags.key_name = "Main";
    std::istringstream in;
    ResolvedKey r = resolve_api_key(flags, std::nullopt, in, lookup);
    CHECK(r.error.empty());
    CHECK_EQ(r.key, std::string("SYNTHETIC-KEY-0000-AAAA"));
    CHECK_EQ(r.source, std::string("--key-name"));
    CHECK(fs::exists(paths.protected_file));
    CHECK(notices.back().find("imported 2 API keys") != std::string::npos);

    KeyStore ks;
    std::string err;
    CHECK(load_keys(ks, paths, &err));
    ks.add("Main", "SYNTHETIC-KEY-9999-ZZZZ");
    CHECK(save_keys(ks, paths, &err));
    r = resolve_api_key(flags, std::nullopt, in, lookup);
    CHECK_EQ(r.key, std::string("SYNTHETIC-KEY-9999-ZZZZ"));   // the protected store, not the plain file
    CHECK(notices.back().find("still there") != std::string::npos);

    flags.key_name = "Nobody";
    r = resolve_api_key(flags, std::nullopt, in, lookup);
    CHECK(r.key.empty());
    CHECK(r.error.find("no saved key named 'Nobody'") != std::string::npos);
    CHECK(r.error.find("api_keys.dpapi") != std::string::npos);
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    CHECK_FALSE(has_bak(d));
}

// The restrictive DACL: the protected store is created with an explicit, protected DACL granting
// the current user and SYSTEM only, the same as a control file locked down by hand, and keeps it
// across a save that replaces it. A file written without owner_only in the same folder is the
// control that it is not simply the folder's default.
CM_TEST(key_vault, store_gets_the_restrictive_acl) {
    const fs::path d = scratch("acl");
    const KeyPaths paths = key_paths_in(d, false);
    const std::wstring sid = current_user_sid();
    CHECK(!sid.empty());
    if (sid.empty()) return;
    const std::wstring locked = L"D:P(A;;FA;;;" + sid + L")(A;;FA;;;SY)";
    const fs::path control = d / "control.txt";
    write_bytes(control, "x");
    const std::wstring folder_default = dacl_sddl(control);
    CHECK(set_dacl(control, locked));
    const std::wstring want = dacl_sddl(control);
    CHECK(want.rfind(L"D:P", 0) == 0);
    CHECK(folder_default != want);

    KeyStore ks;
    ks.add("Main", "SYNTHETIC-KEY-0000-AAAA");
    std::string err;
    CHECK(save_keys(ks, paths, &err));
    CHECK(dacl_sddl(paths.protected_file) == want);
    ks.add("Alt", "SYNTHETIC-KEY-1111-BBBB");
    CHECK(save_keys(ks, paths, &err));   // a replacing save
    CHECK(dacl_sddl(paths.protected_file) == want);

    write_bytes(paths.plain_file, kPlainJson);   // the migration path writes it the same way
    const KeyPaths other = key_paths_in(d / "migrated", false);
    fs::create_directories(d / "migrated");
    write_bytes(other.plain_file, kPlainJson);
    CHECK(import_plain_keys(other).outcome == ImportResult::Outcome::Imported);
    CHECK(dacl_sddl(other.protected_file) == want);
}

// ---- R12: no path loses a key ---------------------------------------------------------------

namespace {

// The bytes of a protected store holding @p keys (name, key), made ahead of time: a hook that
// plays another process writes them without going through the store's own functions.
std::string protected_bytes(const std::vector<std::pair<std::string, std::string>>& keys) {
    KeyStore ks;
    for (const auto& [n, k] : keys) ks.add(n, k);
    std::string text = ks.to_json_text(), blob, err;
    const bool ok = protect_bytes(text, blob, err);
    secure_wipe(text);
    return ok ? std::string("CMKEYS1\n") + blob : std::string();
}

// The names a protected store at @p file holds, or {"<unreadable>"}.
std::set<std::string> protected_names(const fs::path& file) {
    KeyStore ks;
    std::string err;
    if (!load_protected(ks, file, &err)) return {"<unreadable>"};
    std::set<std::string> out;
    for (const ApiKey& k : ks.list()) out.insert(k.name);
    return out;
}

struct ClearHooks {
    ~ClearHooks() {
        detail::set_key_file_test_hook(nullptr);
        castlemist::core::set_write_atomic_fault_hook(nullptr);
    }
};

} // namespace

// R12 M1: two Manage keys windows load the same store; the first adds Alt, the second (its
// snapshot now stale) renames Main. The second save must not drop Alt.
CM_TEST(key_vault, stale_snapshot_save_does_not_drop_another_windows_key) {
    const fs::path d = scratch("stale_save");
    const KeyPaths paths = key_paths_in(d, false);
    std::string err;
    {
        KeyStore first;
        first.add("Main", "SYNTHETIC-KEY-0000-AAAA");
        CHECK(save_keys(first, paths, &err));
    }
    KeyStore one, two;
    CHECK(load_keys(one, paths, &err));
    CHECK(load_keys(two, paths, &err));
    one.add("Alt", "SYNTHETIC-KEY-1111-BBBB");
    CHECK(save_keys(one, paths, &err));
    CHECK(two.rename("Main", "Prime"));
    err.clear();
    const bool saved = save_keys(two, paths, &err);
    CHECK_FALSE(saved);
    CHECK(err.find("changed") != std::string::npos);
    CHECK(protected_names(paths.protected_file).count("Alt") == 1);
    one.add("Third", "SYNTHETIC-KEY-3333-DDDD");   // the window that saved last goes on saving
    CHECK(save_keys(one, paths, &err));
    CHECK((protected_names(paths.protected_file) == std::set<std::string>{"Main", "Alt", "Third"}));
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi"}));   // no lock file is left
}

// R12 M1: a store another process creates between the migration's check and its rename is not
// replaced; the plain file is kept.
CM_TEST(key_vault, import_does_not_replace_a_store_created_meanwhile) {
    const fs::path d = scratch("import_race");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    const std::string other = protected_bytes({{"Other", "SYNTHETIC-KEY-9999-ZZZZ"}});
    CHECK(!other.empty());
    ClearHooks clear;
    bool fired = false;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep step, const std::string&) {
        if (step == castlemist::core::AtomicStep::Replace && !fired) {
            fired = true;
            write_bytes(paths.protected_file, other);   // the other process wins the race
        }
        return 0ul;
    });
    const ImportResult r = import_plain_keys(paths);
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(fired);
    CHECK(r.outcome != ImportResult::Outcome::Imported);
    CHECK_EQ(read_bytes(paths.protected_file), other);
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi", "api_keys.json"}));
}

// R12 M2: the plain file (or the protected store) changing after delete_plain_key_file compared
// them must not be deleted with a key the protected store lacks.
CM_TEST(key_vault, delete_plain_never_removes_a_file_changed_after_the_check) {
    const std::string late =
        "{\"keys\": [{\"name\": \"Main\", \"key\": \"SYNTHETIC-KEY-0000-AAAA\"}, "
        "{\"name\": \"Alt\", \"key\": \"SYNTHETIC-KEY-1111-BBBB\"}, "
        "{\"name\": \"Late\", \"key\": \"SYNTHETIC-KEY-4444-EEEE\"}]}\n";
    const std::string main_only = protected_bytes({{"Main", "SYNTHETIC-KEY-0000-AAAA"}});
    CHECK(!main_only.empty());
    ClearHooks clear;
    for (int which = 0; which < 2; ++which) {
        const fs::path d = scratch(which == 0 ? "delete_race_plain" : "delete_race_protected");
        const KeyPaths paths = key_paths_in(d, false);
        write_bytes(paths.plain_file, kPlainJson);
        CHECK(import_plain_keys(paths).outcome == ImportResult::Outcome::Imported);
        bool changed = false;
        detail::set_key_file_test_hook([&](detail::KeyFileStep step, const fs::path&) -> unsigned long {
            if (step != detail::KeyFileStep::BeforePlainDelete) return 0;
            std::string why;
            if (which == 0)   // a plain-mode castlemist saves a new key into the plain file
                changed = castlemist::core::write_atomic(paths.plain_file, late, why);
            else              // another castlemist saves a protected store without Alt
                changed = castlemist::core::write_atomic(paths.protected_file, main_only, why);
            return 0;
        });
        std::string err;
        const bool deleted = delete_plain_key_file(paths, &err);
        detail::set_key_file_test_hook(nullptr);
        const bool plain_there = fs::exists(paths.plain_file);
        CHECK(deleted != plain_there);
        if (which == 0) {
            CHECK(!(changed && !plain_there));   // never "Late" written and then deleted
        } else {
            // Alt is still saved somewhere: in the plain file or in the protected store.
            CHECK(plain_there || protected_names(paths.protected_file).count("Alt") == 1);
        }
    }
}

// R12 M3: a migration whose new store is changed by someone else before it is read back does
// not remove that store.
CM_TEST(key_vault, import_never_removes_a_store_changed_after_publication) {
    const fs::path d = scratch("import_rollback");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    const std::string extra = protected_bytes({{"Main", "SYNTHETIC-KEY-0000-AAAA"},
                                               {"Alt", "SYNTHETIC-KEY-1111-BBBB"},
                                               {"Extra", "SYNTHETIC-KEY-5555-FFFF"}});
    CHECK(!extra.empty());
    ClearHooks clear;
    detail::set_key_file_test_hook([&](detail::KeyFileStep step, const fs::path& p) -> unsigned long {
        if (step == detail::KeyFileStep::AfterImportPublish) write_bytes(p, extra);   // the app adds Extra
        return 0;
    });
    const ImportResult r = import_plain_keys(paths);
    detail::set_key_file_test_hook(nullptr);
    CHECK(fs::exists(paths.protected_file));
    CHECK((protected_names(paths.protected_file) == std::set<std::string>{"Main", "Alt", "Extra"}));
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    if (r.outcome == ImportResult::Outcome::Failed) CHECK(r.error.find("removed") == std::string::npos);
}

// R12 M4: a lookup that fails for any reason but "not found" is not an empty store: no import
// replaces the store, no deletion goes ahead, no load reads it as empty.
CM_TEST(key_vault, lookup_errors_are_not_taken_for_a_missing_file) {
    const std::string other = protected_bytes({{"Other", "SYNTHETIC-KEY-9999-ZZZZ"}});
    const std::string main_only = protected_bytes({{"Main", "SYNTHETIC-KEY-0000-AAAA"}});
    ClearHooks clear;
    {   // the protected store cannot be looked up: no import over it, no empty load
        const fs::path d = scratch("lookup_import");
        const KeyPaths paths = key_paths_in(d, false);
        write_bytes(paths.plain_file, kPlainJson);
        write_bytes(paths.protected_file, other);
        detail::set_key_file_test_hook([&](detail::KeyFileStep step, const fs::path& p) -> unsigned long {
            return step == detail::KeyFileStep::Lookup && p == paths.protected_file ? ERROR_ACCESS_DENIED : 0;
        });
        const ImportResult r = import_plain_keys(paths);
        KeyStore ks;
        std::string err;
        const bool loaded = load_keys(ks, paths, &err);
        detail::set_key_file_test_hook(nullptr);
        CHECK(r.outcome == ImportResult::Outcome::Failed);
        CHECK(!r.error.empty());
        CHECK_FALSE(loaded);
        CHECK_EQ(read_bytes(paths.protected_file), other);
    }
    {   // the plain file's second lookup fails (it reads as empty): it must not be deleted
        const fs::path d = scratch("lookup_delete_once");
        const KeyPaths paths = key_paths_in(d, false);
        write_bytes(paths.plain_file, kPlainJson);
        write_bytes(paths.protected_file, main_only);   // Alt is only in the plain file
        int seen = 0;
        detail::set_key_file_test_hook([&](detail::KeyFileStep step, const fs::path& p) -> unsigned long {
            if (step != detail::KeyFileStep::Lookup || p != paths.plain_file) return 0;
            return ++seen > 1 ? ERROR_ACCESS_DENIED : 0;
        });
        std::string err;
        CHECK_FALSE(delete_plain_key_file(paths, &err));
        detail::set_key_file_test_hook(nullptr);
        CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    }
    {   // the plain file cannot be looked up at all: refused, not "nothing to delete"
        const fs::path d = scratch("lookup_delete");
        const KeyPaths paths = key_paths_in(d, false);
        write_bytes(paths.plain_file, kPlainJson);
        write_bytes(paths.protected_file, main_only);
        detail::set_key_file_test_hook([&](detail::KeyFileStep step, const fs::path& p) -> unsigned long {
            return step == detail::KeyFileStep::Lookup && p == paths.plain_file ? ERROR_ACCESS_DENIED : 0;
        });
        std::string err;
        const bool deleted = delete_plain_key_file(paths, &err);
        detail::set_key_file_test_hook(nullptr);
        CHECK_FALSE(deleted);
        CHECK(!err.empty());
        CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
    }
}

// R12 (profile): with neither the known folder nor %APPDATA% absolute there is no protected store
// path, never a relative one; every protected-mode operation then fails with the reason.
CM_TEST(key_vault, no_profile_folder_is_an_error_not_a_relative_store) {
    std::string err;
    CHECK(profile_key_folder({}, {}, err).empty());
    CHECK(err.find("AppData") != std::string::npos);
    err.clear();
    CHECK(profile_key_folder(fs::path("relative"), fs::path("also\relative"), err).empty());
    CHECK(!err.empty());
    err.clear();
    const fs::path abs = fs::path(CM_TEST_SCRATCH_DIR) / "profile";
    CHECK(profile_key_folder({}, abs, err) == abs / "castlemist");   // the %APPDATA% fallback
    CHECK(profile_key_folder(abs / "known", abs, err) == abs / "known" / "castlemist");

    KeyPaths paths;   // what default_key_paths gives without a profile folder
    paths.unresolved = "no AppData folder";
    paths.plain_file = fs::path(CM_TEST_SCRATCH_DIR) / "profile" / "api_keys.json";
    KeyStore ks;
    ks.add("Main", "SYNTHETIC-KEY-0000-AAAA");
    CHECK_FALSE(save_keys(ks, paths, &err));
    CHECK_EQ(err, std::string("no AppData folder"));
    CHECK_FALSE(load_keys(ks, paths, &err));
    CHECK(import_plain_keys(paths).outcome == ImportResult::Outcome::Failed);
    CHECK_FALSE(delete_plain_key_file(paths, &err));
    CHECK(paths.protected_file.empty());   // no relative path was made up
}

// R12 M1: a change waits for another holder of the store's lock (another window or gw2dat_cli)
// and goes ahead once it is released; the lock file goes with it.
CM_TEST(key_vault, a_save_waits_for_the_stores_lock) {
    const fs::path d = scratch("lock_wait");
    const KeyPaths paths = key_paths_in(d, false);
    const fs::path lock_file = d / "api_keys.dpapi.lock";
    HANDLE held = CreateFileW(lock_file.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_ALWAYS,
                              FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    std::atomic<bool> done{false};
    bool saved = false;
    std::string err;
    std::thread t([&] {
        KeyStore ks;
        ks.add("Main", "SYNTHETIC-KEY-0000-AAAA");
        saved = save_keys(ks, paths, &err);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const bool waited = !done;
    CloseHandle(held);
    t.join();
    CHECK(waited);
    CHECK(saved);
    CHECK((protected_names(paths.protected_file) == std::set<std::string>{"Main"}));
    CHECK((listing(d) == std::set<std::string>{"api_keys.dpapi"}));
}

// R12 M3: a close that fails after the new store was renamed into place still leaves a complete,
// checked store: the migration reads it back and reports it imported; nothing is removed.
CM_TEST(key_vault, import_survives_a_close_failure_after_publication) {
    const fs::path d = scratch("import_close_fail");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    ClearHooks clear;
    castlemist::core::set_write_atomic_fault_hook([](castlemist::core::AtomicStep step, const std::string&) {
        return step == castlemist::core::AtomicStep::Close ? static_cast<unsigned long>(ERROR_ACCESS_DENIED) : 0ul;
    });
    const ImportResult r = import_plain_keys(paths);
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(r.outcome == ImportResult::Outcome::Imported);
    CHECK((protected_names(paths.protected_file) == std::set<std::string>{"Main", "Alt"}));
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
}

// A plain key with the name of a protected one but another value is not covered by the
// protected store: the plain file is not deleted.
CM_TEST(key_vault, delete_plain_refuses_a_same_name_with_another_value) {
    const fs::path d = scratch("delete_same_name");
    const KeyPaths paths = key_paths_in(d, false);
    write_bytes(paths.plain_file, kPlainJson);
    write_bytes(paths.protected_file, protected_bytes({{"Main", "SYNTHETIC-KEY-0000-AAAA"},
                                                       {"Alt", "SYNTHETIC-KEY-1111-OTHER"}}));
    std::string err;
    CHECK_FALSE(delete_plain_key_file(paths, &err));
    CHECK(err.find("Alt") != std::string::npos);
    CHECK(err.find("SYNTHETIC") == std::string::npos);
    CHECK_EQ(read_bytes(paths.plain_file), std::string(kPlainJson));
}
