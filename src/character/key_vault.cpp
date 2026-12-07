#include "castlemist/character/key_vault.h"

#include "castlemist/character/key_source.h"
#include "castlemist/core/write_atomic.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincrypt.h>   // not in WIN32_LEAN_AND_MEAN
#include <shlobj.h>
#endif

namespace castlemist::character {
namespace fs = std::filesystem;

namespace {

// The protected store's first bytes: a castlemist key store, format 1.
constexpr char kMagic[] = "CMKEYS1\n";
constexpr size_t kMagicSize = sizeof(kMagic) - 1;

#ifdef _WIN32
// DPAPI's optional entropy: a fixed application string, so another program running as the same
// user cannot decrypt the blob by calling CryptUnprotectData without knowing it.
constexpr char kEntropy[] = "castlemist GW2 API keys / DPAPI entropy v1";

std::string win_message(DWORD e) { return std::error_code(static_cast<int>(e), std::system_category()).message(); }

std::wstring env_w(const wchar_t* name) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n == 0) return {};
    std::wstring v(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, v.data(), n);
    v.resize(got);
    return v;
}

fs::path known_roaming_app_data() {
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &p)) && p) out = p;
    CoTaskMemFree(p);
    return out;
}

// RAII for a Win32 file handle.
class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : h_(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle& operator=(Handle&& o) noexcept {
        std::swap(h_, o.h_);
        return *this;
    }
    ~Handle() { close(); }
    HANDLE get() const { return h_; }
    bool valid() const { return h_ != INVALID_HANDLE_VALUE; }
    /// Close now; false when CloseHandle fails.
    bool close() {
        if (!valid()) return true;
        const bool ok = CloseHandle(h_) != 0;
        h_ = INVALID_HANDLE_VALUE;
        return ok;
    }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

// RAII for memory LocalAlloc'ed by DPAPI; @p wipe: zero it first (decrypted keys).
struct LocalBlob {
    DATA_BLOB b{};
    bool wipe = false;
    LocalBlob() = default;
    LocalBlob(const LocalBlob&) = delete;
    LocalBlob& operator=(const LocalBlob&) = delete;
    ~LocalBlob() {
        if (!b.pbData) return;
        if (wipe) SecureZeroMemory(b.pbData, b.cbData);
        LocalFree(b.pbData);
    }
};
#endif

// Every key of @p a is in @p b with the same value, and the other way round.
bool same_keys(const KeyStore& a, const KeyStore& b) {
    if (a.list().size() != b.list().size()) return false;
    for (const ApiKey& k : a.list()) {
        const ApiKey* o = b.get(k.name);
        if (!o || o->key != k.key) return false;
    }
    return true;
}

// R12 (profile): the protected store needs a resolved folder.
bool usable(const KeyPaths& paths, std::string* error) {
    if (paths.plain_mode || paths.unresolved.empty()) return true;
    if (error) *error = paths.unresolved;
    return false;
}

bool make_parent(const fs::path& file, std::string* error) {
    std::error_code ec;
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    if (!ec) return true;
    if (error) *error = "cannot create " + file.parent_path().string() + ": " + ec.message();
    return false;
}

// R12 M1: serialises every change to one key store (its save, the migration into it, the
// deletion of the plain file next to it) across castlemist windows, processes and gw2dat_cli.
// The lock is "<store>.lock" beside the store, opened with no sharing and FILE_FLAG_DELETE_ON_CLOSE:
// whoever holds it open holds the lock, and the file goes when its handle closes, also when the
// process dies. OPEN_ALWAYS rather than CREATE_NEW, so a file left by a power cut is taken over
// instead of blocking for ever. Another holder is waited for up to 10 s; then the change is
// refused (never made unlocked). Readers do not take it.
class StoreLock {
public:
    StoreLock() = default;
    StoreLock(const StoreLock&) = delete;
    StoreLock& operator=(const StoreLock&) = delete;

    bool acquire(const fs::path& store, std::string* error) {
#ifdef _WIN32
        const fs::path p = store.parent_path() / (store.filename().native() + L".lock");
        const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        for (int wait_ms = 1;; wait_ms = std::min(wait_ms * 2, 100)) {
            HANDLE h = CreateFileW(p.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_ALWAYS,
                                   FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                h_ = Handle(h);
                return true;
            }
            const DWORD e = GetLastError();
            // Held by another (sharing), or its last holder's delete still pending (access denied).
            const bool busy = e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED || e == ERROR_LOCK_VIOLATION;
            if (!busy || std::chrono::steady_clock::now() >= give_up) {
                if (error)
                    *error = "cannot lock the API key store " + store.string() + " (" + p.string() + ": " +
                             detail::win32_message(e) + ")" +
                             (busy ? "; another castlemist window or gw2dat_cli is changing the keys. Try again "
                                     "in a moment. Nothing was changed"
                                   : "; nothing was changed");
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(wait_ms));
        }
#else
        (void)store;
        (void)error;
        return true;
#endif
    }

private:
#ifdef _WIN32
    Handle h_;   // closing it deletes the lock file
#endif
};

// The protected file format around a DPAPI blob: magic + blob of the store's JSON text.
bool encode_protected(const KeyStore& store, std::string& bytes, std::string& why) {
    std::string text = store.to_json_text(), blob;
    WipeOnExit wipe_text(text);
    if (!protect_bytes(text, blob, why)) return false;
    bytes.reserve(kMagicSize + blob.size());
    bytes.assign(kMagic, kMagicSize);
    bytes += blob;
    return true;
}

// Decode the protected file's @p bytes (read from @p file) into @p out; false with a message
// saying what is wrong, the file being left as it is.
bool decode_protected(const std::string& bytes, const fs::path& file, KeyStore& out, std::string* error) {
    const std::string damaged =
        " It has been left as it is. If it cannot be restored, delete it and add the keys again "
        "(Manage keys).";
    if (bytes.size() <= kMagicSize || std::memcmp(bytes.data(), kMagic, kMagicSize) != 0) {
        if (error) *error = file.string() + " is not a castlemist protected key store (damaged?)." + damaged;
        return false;
    }
    std::string text, why;
    WipeOnExit wipe_text(text);
    if (!unprotect_bytes(std::string_view(bytes).substr(kMagicSize), text, why)) {
        if (error)
            *error = file.string() + " cannot be decrypted (" + why +
                     "). It is damaged, or it was saved by another Windows user or on another PC." + damaged;
        return false;
    }
    std::string parse_error;
    if (!out.from_json_text(text, file.string(), &parse_error)) {
        if (error) *error = parse_error + "." + damaged;
        return false;
    }
    return true;
}

} // namespace

fs::path profile_key_folder(const fs::path& known_folder, const fs::path& appdata_env, std::string& error) {
    for (const fs::path& base : {known_folder, appdata_env})
        if (!base.empty() && base.is_absolute()) return base / "castlemist";
    error = "cannot find this Windows user's AppData folder (neither the known folder nor %APPDATA% gives an "
            "absolute path), so there is no place for the protected key store; set " +
            std::string(kKeyDirEnv) + " to an absolute folder";
    return {};
}

KeyPaths key_paths_in(const fs::path& dir, bool plain_mode) {
    KeyPaths p;
    p.protected_file = dir / kProtectedKeyFileName;
    p.plain_file = dir / "api_keys.json";
    p.plain_mode = plain_mode;
    return p;
}

KeyPaths default_key_paths(bool plain_flag) {
#ifdef _WIN32
    const bool plain = plain_flag || env_w(L"CASTLEMIST_PLAIN_KEYS") == L"1";
    if (const std::wstring dir = env_w(L"CASTLEMIST_KEY_DIR"); !dir.empty()) return key_paths_in(dir, plain);
    KeyPaths p;
    // R12: no relative fallback; with no usable profile folder the protected store is refused.
    const fs::path folder = profile_key_folder(known_roaming_app_data(), env_w(L"APPDATA"), p.unresolved);
    if (!folder.empty()) p.protected_file = folder / kProtectedKeyFileName;
    p.plain_file = default_key_file();
    p.plain_mode = plain;
    return p;
#else
    // No DPAPI: the plain api_keys.json, as before KEY1.
    (void)plain_flag;
    KeyPaths p;
    if (const char* dir = std::getenv(kKeyDirEnv); dir && *dir) p = key_paths_in(dir, true);
    else p.plain_file = default_key_file();
    p.plain_mode = true;
    return p;
#endif
}

bool protect_bytes(std::string_view plain, std::string& out, std::string& error) {
#ifdef _WIN32
    if (plain.size() > MAXDWORD) {   // R12: DPAPI takes a DWORD length
        error = "cannot encrypt the keys (DPAPI): too large";
        return false;
    }
    DATA_BLOB in{static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))};
    DATA_BLOB ent{static_cast<DWORD>(sizeof(kEntropy) - 1), reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy))};
    LocalBlob blob;   // R12: freed however this returns
    if (!CryptProtectData(&in, L"castlemist API keys", &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &blob.b)) {
        error = "cannot encrypt the keys (DPAPI): " + win_message(GetLastError());
        return false;
    }
    out.assign(reinterpret_cast<const char*>(blob.b.pbData), blob.b.cbData);
    return true;
#else
    (void)plain;
    (void)out;
    error = "protected key storage (DPAPI) is only available on Windows";
    return false;
#endif
}

bool unprotect_bytes(std::string_view blob, std::string& out, std::string& error) {
#ifdef _WIN32
    if (blob.size() > MAXDWORD) {
        error = "too large";
        return false;
    }
    DATA_BLOB in{static_cast<DWORD>(blob.size()), reinterpret_cast<BYTE*>(const_cast<char*>(blob.data()))};
    DATA_BLOB ent{static_cast<DWORD>(sizeof(kEntropy) - 1), reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy))};
    LocalBlob plain;   // R12: the decrypted keys, wiped and freed however this returns
    plain.wipe = true;
    if (!CryptUnprotectData(&in, nullptr, &ent, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain.b)) {
        error = win_message(GetLastError());
        return false;
    }
    out.assign(reinterpret_cast<const char*>(plain.b.pbData), plain.b.cbData);
    return true;
#else
    (void)blob;
    (void)out;
    error = "protected key storage (DPAPI) is only available on Windows";
    return false;
#endif
}

bool load_protected(KeyStore& store, const fs::path& file, std::string* error) {
    std::string bytes, why;
    switch (detail::read_key_file(file, bytes, why)) {
    case detail::KeyFileRead::Absent:
        store.clear();
        store.set_origin(file, false, {});
        return true;
    case detail::KeyFileRead::Failed:   // R12 M4: not "no store"
        if (error) *error = why + ". It has been left as it is.";
        return false;
    case detail::KeyFileRead::Read: break;
    }
    if (!decode_protected(bytes, file, store, error)) return false;
    store.set_origin(file, true, std::move(bytes));
    return true;
}

bool load_keys(KeyStore& store, const KeyPaths& paths, std::string* error) {
    if (!usable(paths, error)) return false;
    return paths.plain_mode ? store.load(paths.plain_file, error) : load_protected(store, paths.protected_file, error);
}

bool save_keys(const KeyStore& store, const KeyPaths& paths, std::string* error) {
    if (!usable(paths, error)) return false;
    const fs::path& file = paths.active();
    if (!paths.plain_mode && !make_parent(file, error)) return false;
    StoreLock lock;
    if (!lock.acquire(file, error)) return false;
    // R12 M1: under the lock, the file must still be what this store was loaded from (or last
    // saved as): otherwise another window or process changed it, and replacing it would drop
    // that change.
    std::string current, why;
    WipeOnExit wipe_current(current);
    const detail::KeyFileRead now = detail::read_key_file(file, current, why);
    if (now == detail::KeyFileRead::Failed) {
        if (error) *error = why + "; nothing was saved";
        return false;
    }
    const KeyStore::Origin& o = store.origin();
    const bool absent = now == detail::KeyFileRead::Absent;
    const bool ours = o.file == file;
    const bool unchanged = ours ? (absent ? !o.present : o.present && o.bytes == current) : absent;
    if (!unchanged) {
        if (error)
            *error = file.string() +
                     (ours ? " was changed by another castlemist window or program after these keys were loaded"
                           : " already exists and these keys were not loaded from it") +
                     ". Nothing was saved, so nothing in it was lost. Load the keys again and make the "
                     "change again.";
        return false;
    }
    std::string bytes;
    WipeOnExit wipe_bytes(bytes);
    core::WriteAtomicOptions opts;
    opts.no_replace = absent;   // R12 M1: a first store never replaces one that appears meanwhile
    if (paths.plain_mode) {
        bytes = store.to_json_text();
        opts.keep_security = true;   // R10: the plain file keeps the DACL the user gave it
    } else {
        if (!encode_protected(store, bytes, why)) {
            if (error) *error = "cannot write " + file.string() + ": " + why;
            return false;
        }
        opts.owner_only = true;   // the current user and SYSTEM, from creation on
    }
    bool published = false;
    const bool ok = core::write_atomic(file, bytes, why, opts, &published);
    if (published) store.set_origin(file, true, bytes);   // the file holds these bytes now
    if (ok) return true;
    if (error) *error = "cannot write " + file.string() + ": " + why;
    return false;
}

KeyStoreState key_store_state(const KeyPaths& paths) {
    if (paths.plain_mode) return KeyStoreState::PlainMode;
    if (!paths.unresolved.empty()) return KeyStoreState::Protected;   // loading it reports why
    std::string why;
    // R12 M4: a lookup that fails is not "absent": the protected store counts as there (loading
    // it then reports the error), a plain file as waiting (the import then reports it).
    if (detail::key_file_presence(paths.protected_file, why) != detail::KeyFilePresence::Absent)
        return KeyStoreState::Protected;
    return detail::key_file_presence(paths.plain_file, why) != detail::KeyFilePresence::Absent
               ? KeyStoreState::MigrationPending
               : KeyStoreState::NoKeys;
}

ImportResult import_plain_keys(const KeyPaths& paths) {
    ImportResult r;
    if (paths.plain_mode) return r;
    r.outcome = ImportResult::Outcome::Failed;
    if (!usable(paths, &r.error)) return r;
    const std::string kept = "; " + paths.plain_file.string() + " is still used as it is";
    // A cheap look first, without the lock: an existing store is never replaced.
    std::string why;
    switch (detail::key_file_presence(paths.protected_file, why)) {
    case detail::KeyFilePresence::Present: r.outcome = ImportResult::Outcome::NotNeeded; return r;
    case detail::KeyFilePresence::Unknown: r.error = why + kept; return r;   // R12 M4
    case detail::KeyFilePresence::Absent: break;
    }
    switch (detail::key_file_presence(paths.plain_file, why)) {
    case detail::KeyFilePresence::Absent: r.outcome = ImportResult::Outcome::NotNeeded; return r;
    case detail::KeyFilePresence::Unknown: r.error = why; return r;
    case detail::KeyFilePresence::Present: break;
    }
    if (!make_parent(paths.protected_file, &r.error)) return r;
    StoreLock lock;
    if (!lock.acquire(paths.protected_file, &r.error)) return r;
    // Again under the lock, reading: another process may have made the store meanwhile.
    std::string current;
    switch (detail::read_key_file(paths.protected_file, current, why)) {
    case detail::KeyFileRead::Read: r.outcome = ImportResult::Outcome::NotNeeded; return r;
    case detail::KeyFileRead::Failed: r.error = why + kept; return r;
    case detail::KeyFileRead::Absent: break;
    }
    KeyStore plain;
    {
        std::string text;
        WipeOnExit wipe_text(text);
        switch (detail::read_key_file(paths.plain_file, text, why)) {
        case detail::KeyFileRead::Absent: r.outcome = ImportResult::Outcome::NotNeeded; return r;
        case detail::KeyFileRead::Failed: r.error = why; return r;
        case detail::KeyFileRead::Read: break;
        }
        if (!plain.from_json_text(text, paths.plain_file.string(), &r.error)) return r;
    }
    // R12 M3: the new store is checked before it is published (decrypted in memory and compared),
    // so nothing published is ever removed again.
    std::string bytes;
    if (!encode_protected(plain, bytes, why)) {
        r.error = "cannot write " + paths.protected_file.string() + ": " + why + kept;
        return r;
    }
    {
        KeyStore check;
        if (!decode_protected(bytes, paths.protected_file, check, &why) || !same_keys(plain, check)) {
            r.error = "the encrypted keys did not decrypt to the same keys (" + why + "); nothing was written" + kept;
            return r;
        }
    }
    core::WriteAtomicOptions opts;
    opts.owner_only = true;   // the current user and SYSTEM, from creation on
    opts.no_replace = true;   // R12 M1: never over a store that appeared meanwhile
    bool published = false;
    const bool ok = core::write_atomic(paths.protected_file, bytes, why, opts, &published);
    if (!published) {
        // Not written. A store made meanwhile by something that does not take the lock (the
        // no-replace rename refused) is kept, and used from now on.
        std::string winner, ignored;
        if (detail::read_key_file(paths.protected_file, winner, ignored) == detail::KeyFileRead::Read) {
            r.outcome = ImportResult::Outcome::NotNeeded;
            r.error.clear();
            return r;
        }
        r.error = "cannot write " + paths.protected_file.string() + ": " + why + kept;
        return r;
    }
    detail::key_file_test_hook(detail::KeyFileStep::AfterImportPublish, paths.protected_file);
    // Published (a close failure after the rename included: the name holds the bytes). Read back
    // what is at the name now; it is never removed: if it is not ours, someone else wrote it.
    std::string back;
    const detail::KeyFileRead got = detail::read_key_file(paths.protected_file, back, why);
    if (got == detail::KeyFileRead::Read && back == bytes) {
        r.outcome = ImportResult::Outcome::Imported;
        r.keys = plain.list().size();
        r.error.clear();
        return r;
    }
    r.error = "the protected key store " + paths.protected_file.string() +
              (got == detail::KeyFileRead::Read
                   ? " was changed by another program right after it was written"
                   : " was written but cannot be read back (" + why + ")") +
              (ok ? std::string() : " (closing it reported an error)") + "; it was left as it is, and " +
              paths.plain_file.string() + " was not changed or deleted";
    return r;
}

bool plain_file_left_over(const KeyPaths& paths) {
    if (paths.plain_mode || !paths.unresolved.empty()) return false;
    std::string why;
    if (detail::key_file_presence(paths.plain_file, why) != detail::KeyFilePresence::Present) return false;
    KeyStore s;
    return load_protected(s, paths.protected_file, nullptr) && s.origin().present;
}

bool plain_only_key_names(const KeyPaths& paths, std::vector<std::string>& names, std::string* error) {
    names.clear();
    if (!usable(paths, error)) return false;
    // R12 M4: both files are required here; absent is an error, not an empty store.
    KeyStore plain, prot;
    if (!plain.load(paths.plain_file, error) || !load_protected(prot, paths.protected_file, error)) return false;
    for (const fs::path& f : {paths.plain_file, paths.protected_file}) {
        const KeyStore& s = f == paths.plain_file ? plain : prot;
        if (!s.origin().present) {
            if (error) *error = f.string() + " does not exist";
            return false;
        }
    }
    for (const ApiKey& k : plain.list()) {
        const ApiKey* o = prot.get(k.name);
        if (!o || o->key != k.key) names.push_back(k.name);
    }
    return true;
}

bool delete_plain_key_file(const KeyPaths& paths, std::string* error) {
    if (paths.plain_mode) {
        if (error) *error = "plain key mode is on (" + std::string(kPlainKeysEnv) + " / --plain-keys): " +
                            paths.plain_file.string() + " is the key store and is not deleted";
        return false;
    }
    if (!usable(paths, error)) return false;
#ifdef _WIN32
    // R12 M2: both files are opened, read and compared through handles that deny writing and
    // deleting to everyone else, and the plain file is deleted through its own handle. Neither can
    // be replaced or rewritten between the comparison and the deletion, and the file deleted is
    // the file compared.
    const auto open_pinned = [](const fs::path& f, DWORD access, Handle& h, DWORD& e) {
        e = detail::key_file_test_hook(detail::KeyFileStep::Lookup, f);
        if (e) return;
        h = Handle(CreateFileW(f.c_str(), access, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                               nullptr));
        if (!h.valid()) e = GetLastError();
    };
    const auto missing = [](DWORD e) { return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND; };
    StoreLock lock;
    if (!lock.acquire(paths.protected_file, error)) return false;
    Handle ph, lh;
    DWORD e = 0;
    open_pinned(paths.protected_file, GENERIC_READ, ph, e);
    if (e) {
        if (error)
            *error = missing(e) ? "there is no protected key store yet (" + paths.protected_file.string() + ")"
                                : "cannot open " + paths.protected_file.string() + ": " + detail::win32_message(e) +
                                      "; nothing was deleted";
        return false;
    }
    open_pinned(paths.plain_file, GENERIC_READ | DELETE, lh, e);
    if (missing(e)) return true;   // definitely not there: nothing to delete
    if (e) {
        if (error)
            *error = "cannot open " + paths.plain_file.string() + ": " + detail::win32_message(e) +
                     "; nothing was deleted";
        return false;
    }
    KeyStore plain, prot;
    {
        std::string bytes;
        WipeOnExit wipe_bytes(bytes);
        unsigned long code = 0;
        if (!detail::read_key_handle(ph.get(), bytes, code)) {
            if (error) *error = "cannot read " + paths.protected_file.string() + ": " + detail::win32_message(code);
            return false;
        }
        if (!decode_protected(bytes, paths.protected_file, prot, error)) return false;
        if (!detail::read_key_handle(lh.get(), bytes, code)) {
            if (error) *error = "cannot read " + paths.plain_file.string() + ": " + detail::win32_message(code);
            return false;
        }
        if (!plain.from_json_text(bytes, paths.plain_file.string(), error)) return false;
    }
    std::string list;
    for (const ApiKey& k : plain.list()) {
        const ApiKey* o = prot.get(k.name);
        if (!o || o->key != k.key) list += (list.empty() ? "" : ", ") + k.name;
    }
    if (!list.empty()) {
        if (error)
            *error = paths.plain_file.string() + " holds keys the protected store does not (" + list +
                     "); add them with Manage keys first, or delete the file yourself";
        return false;
    }
    detail::key_file_test_hook(detail::KeyFileStep::BeforePlainDelete, paths.plain_file);
    FILE_DISPOSITION_INFO del{TRUE};
    if (!SetFileInformationByHandle(lh.get(), FileDispositionInfo, &del, sizeof del)) {
        if (error)
            *error = "cannot delete " + paths.plain_file.string() + ": " + detail::win32_message(GetLastError());
        return false;
    }
    if (!lh.close()) {   // the deletion happens at this close
        if (error)
            *error = paths.plain_file.string() + " was marked for deletion, but closing it failed (" +
                     detail::win32_message(GetLastError()) + "); check whether it is gone";
        return false;
    }
    return true;
#else
    if (error) *error = "protected key storage (DPAPI) is only available on Windows";
    return false;
#endif
}

std::string key_migration_notice(const KeyPaths& paths, const ImportResult& r, const std::string& delete_hint) {
    if (r.outcome == ImportResult::Outcome::Failed)
        return "could not move the API keys into protected storage: " + r.error;
    if (r.outcome == ImportResult::Outcome::Imported)
        return "imported " + std::to_string(r.keys) + " API key" + (r.keys == 1 ? "" : "s") + " from " +
               paths.plain_file.string() + " into the protected store " + paths.protected_file.string() +
               " (encrypted for this Windows user). The plain-text file is still there and is no longer "
               "read; delete it with " + delete_hint + ".";
    if (plain_file_left_over(paths))
        return "the plain-text key file " + paths.plain_file.string() + " is still there; castlemist uses " +
               paths.protected_file.string() + ". Delete it with " + delete_hint + ".";
    return {};
}

std::optional<std::string> saved_key(const std::string& name, const KeyPaths& paths, std::string& error,
                                     std::string* notice) {
    const ImportResult r = import_plain_keys(paths);
    if (notice) notice->clear();
    if (r.outcome == ImportResult::Outcome::Failed) {
        error = "could not move the API keys into protected storage: " + r.error;
        return std::nullopt;
    }
    if (notice) *notice = key_migration_notice(paths, r, "`gw2dat_cli keys --delete-plain`");
    KeyStore ks;   // wipes its keys when it goes
    if (!load_keys(ks, paths, &error)) return std::nullopt;
    const ApiKey* k = ks.get(name);
    if (!k) {
        error = "no saved key named '" + name + "' in " + paths.active().string();
        return std::nullopt;
    }
    return k->key;
}

} // namespace castlemist::character
