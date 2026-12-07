#ifndef CASTLEMIST_CHARACTER_KEY_VAULT_H
#define CASTLEMIST_CHARACTER_KEY_VAULT_H

// Where the named GW2 API keys live, protected (KEY1, owner decision K1 of
// 2026-12-04, completing T09b-F04).
//
// Windows: the keys are kept in %APPDATA%\castlemist\api_keys.dpapi, encrypted
// for the current Windows user with DPAPI (CryptProtectData, current-user
// scope, a fixed application entropy). The file is written through the shared
// atomic writer with an explicit, protected DACL: the current user and SYSTEM
// only (WriteAtomicOptions::owner_only).
//
// File format: the 8 bytes "CMKEYS1\n", then the DPAPI blob of the UTF-8 JSON
// text {"keys":[{"name":"Main","key":"..."}]} that KeyStore::save writes.
//
// Plain mode (opt-in): with CASTLEMIST_PLAIN_KEYS=1 in the environment (UI and
// CLI) or `--plain-keys` on the command line, the keys are read from and saved
// to the plain-text api_keys.json beside the exe (default_key_file()), as
// before, and the protected store is not touched.
//
// Migration: when the plain api_keys.json exists and the protected store does
// not, import_plain_keys() copies its keys into a new protected store and
// reads them back. It never deletes the plain file and never makes a backup of
// it; delete_plain_key_file() does that, and the UI and the CLI call it only
// after the user said so (a message box; `gw2dat_cli keys --delete-plain`).
//
// Non-Windows builds: DPAPI does not exist there, so the keys stay in the
// plain api_keys.json (the behaviour before KEY1): default_key_paths() always
// returns plain mode and the protect functions fail.

#include "castlemist/character/key_store.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::character {

/// The protected store's file name, in the key folder.
constexpr const char* kProtectedKeyFileName = "api_keys.dpapi";
/// "1": use the plain api_keys.json (opt-in plain mode).
constexpr const char* kPlainKeysEnv = "CASTLEMIST_PLAIN_KEYS";
/// Test seam (and portable setups): when set, both key files live in this
/// folder instead (<dir>\api_keys.dpapi and <dir>\api_keys.json).
constexpr const char* kKeyDirEnv = "CASTLEMIST_KEY_DIR";

/// Where the keys are read from and saved to.
struct KeyPaths {
    std::filesystem::path protected_file;   ///< <key folder>/api_keys.dpapi
    std::filesystem::path plain_file;       ///< api_keys.json (beside the exe by default)
    bool plain_mode = false;                ///< opt-in: use plain_file only
    /// R12: why there is no protected store path (no usable AppData folder);
    /// empty when protected_file is set. Every protected-mode operation then
    /// fails with this message instead of using a relative path.
    std::string unresolved;
    /// The file keys are loaded from and saved to.
    const std::filesystem::path& active() const { return plain_mode ? plain_file : protected_file; }
};

/// R12: the protected store's folder: <the first absolute one of @p known_folder
/// (the Roaming AppData known folder) and @p appdata_env (%APPDATA%)>\castlemist.
/// Empty with @p error when neither is an absolute path (never a relative one).
std::filesystem::path profile_key_folder(const std::filesystem::path& known_folder,
                                         const std::filesystem::path& appdata_env, std::string& error);

/// Both files inside @p dir (the test seam); @p plain_mode as given.
KeyPaths key_paths_in(const std::filesystem::path& dir, bool plain_mode);

/// The paths the app and the CLI use: %APPDATA%\castlemist\api_keys.dpapi and
/// default_key_file(), or both in $CASTLEMIST_KEY_DIR when it is set. Plain
/// mode when @p plain_flag (`--plain-keys`) or CASTLEMIST_PLAIN_KEYS=1. Always
/// plain mode on non-Windows builds. Creates nothing.
KeyPaths default_key_paths(bool plain_flag = false);

/// DPAPI, current user, the fixed castlemist entropy. @p out receives the blob
/// (protect) or the plain bytes (unprotect). False with @p error on failure;
/// always false on non-Windows builds.
bool protect_bytes(std::string_view plain, std::string& out, std::string& error);
bool unprotect_bytes(std::string_view blob, std::string& out, std::string& error);

/// Load @p store from the protected file @p file. A missing file (Windows says
/// it does not exist) is an empty store. A file that cannot be looked up or
/// read for any other reason (R12), is not a castlemist store or does not
/// decrypt (damaged, or written by another Windows user or PC) -> false with a
/// message saying so; the file is left as it is and @p store unchanged.
bool load_protected(KeyStore& store, const std::filesystem::path& file, std::string* error);

/// Load / save the active store of @p paths (plain or protected). In protected
/// mode a missing store reads as empty; call import_plain_keys() first where a
/// plain file should be migrated.
///
/// R12 save_keys: every change to a store is serialised by a lock file beside
/// it (<store>.lock, deleted when its handle closes) shared by every castlemist
/// window and gw2dat_cli. Under the lock the file must still be what @p store
/// was loaded from or last saved as (KeyStore::origin: same bytes, or still
/// absent); a store not loaded from this file may only create it. Otherwise
/// nothing is written and the error says the keys changed meanwhile, so a stale
/// window never drops another window's key. A store that does not exist yet is
/// created with a no-replace rename. The protected file gets the restrictive
/// DACL (current user and SYSTEM); the plain file keeps its own.
bool load_keys(KeyStore& store, const KeyPaths& paths, std::string* error);
bool save_keys(const KeyStore& store, const KeyPaths& paths, std::string* error);

/// The state of @p paths, read without opening either file's contents.
enum class KeyStoreState {
    PlainMode,          ///< opted in to the plain file
    NoKeys,             ///< protected mode, neither file exists
    Protected,          ///< protected mode, the protected store exists
    MigrationPending,   ///< protected mode, only the plain file exists
};
KeyStoreState key_store_state(const KeyPaths& paths);

struct ImportResult {
    enum class Outcome { NotNeeded, Imported, Failed };
    Outcome outcome = Outcome::NotNeeded;
    size_t keys = 0;        ///< keys imported
    std::string error;      ///< Failed: why (the plain file is untouched)
};

/// Migration: when @p paths is in protected mode, the plain file exists and
/// the protected store does not (a damaged store counts as existing: it is
/// never replaced), copy the plain file's keys into a new protected store.
/// R12: under the store's lock; the encrypted bytes are decrypted and compared
/// before they are published, publication never replaces (a store that
/// appeared meanwhile is kept and the outcome is NotNeeded), and the result is
/// read back but never removed. A lookup that fails for any reason but "does
/// not exist" is Failed, not "no store". The plain file is only read, never
/// changed, deleted or copied.
ImportResult import_plain_keys(const KeyPaths& paths);

/// True when, in protected mode, the protected store exists and reads, and
/// the plain file is still there: the user may be asked to delete it.
bool plain_file_left_over(const KeyPaths& paths);

/// Names of the keys in the plain file that the protected store does not hold
/// with the same key (so deleting the plain file would lose them). False with
/// @p error when either file is missing or cannot be read.
bool plain_only_key_names(const KeyPaths& paths, std::vector<std::string>& names, std::string* error);

/// Delete the plain file, once the user agreed. Refused (false, @p error) in
/// plain mode, when the protected store does not read, or when the plain
/// file holds a key the protected store does not (plain_only_key_names). No
/// backup is made. A missing plain file is success; one that cannot be looked
/// up is refused. R12: under the store's lock, both files are read and compared
/// through handles that deny writing and deleting to others, and the plain file
/// is deleted through its handle, so a file changed after the comparison is
/// never the one deleted.
bool delete_plain_key_file(const KeyPaths& paths, std::string* error);

/// The key saved as @p name in the active store of @p paths, for
/// `--key-name`: runs import_plain_keys() first. @p notice (when given)
/// receives a line for the user when keys were just imported or the plain file
/// is still there; nullopt with @p error when the store does not read or has
/// no such key.
std::optional<std::string> saved_key(const std::string& name, const KeyPaths& paths, std::string& error,
                                     std::string* notice = nullptr);

/// The notice import/left-over line for @p paths after @p r (empty when there
/// is nothing to say). @p delete_hint tells the user how to delete the plain
/// file ("gw2dat_cli keys --delete-plain").
std::string key_migration_notice(const KeyPaths& paths, const ImportResult& r, const std::string& delete_hint);

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_KEY_VAULT_H
