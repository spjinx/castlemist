#ifndef CASTLEMIST_CHARACTER_KEY_STORE_H
#define CASTLEMIST_CHARACTER_KEY_STORE_H

// Named GW2 API keys: {"keys":[{"name":"Main","key":"..."}]}. KeyStore reads
// and writes that JSON as a plain-text file (load / save); where the keys are
// kept is decided in key_vault.h: on Windows, encrypted for the current user
// in %APPDATA%\castlemist\api_keys.dpapi (KEY1), the plain api_keys.json
// beside the castlemist checkout (git-ignored) only by explicit opt-in or as
// the source of a one-time migration.

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::character {

struct ApiKey {
    std::string name;
    std::string key;
};

class KeyStore {
public:
    KeyStore() = default;
    KeyStore(const KeyStore&) = default;
    KeyStore& operator=(const KeyStore&) = default;
    /// Wipes every key it holds (secure_wipe, key_source.h; T09b-F04).
    ~KeyStore();

    /// Missing file -> true with an empty store. Malformed file, or a file
    /// that cannot be looked up or read for any reason but "it does not exist"
    /// (R12) -> false with `*error` set and the store left exactly as it was.
    bool load(const std::filesystem::path& file, std::string* error);
    /// Pretty-printed (2-space indent).
    bool save(const std::filesystem::path& file, std::string* error) const;

    /// The JSON text save() writes; the caller wipes it (secure_wipe).
    std::string to_json_text() const;
    /// Replace the keys with those of JSON @p text, as load() does for a file;
    /// @p source names it in messages. False with `*error` set and the store
    /// unchanged when it is not a key list. @p text is wiped either way.
    bool from_json_text(std::string& text, const std::string& source, std::string* error);

    const std::vector<ApiKey>& list() const { return keys_; }
    /// An existing name has its key replaced in place.
    void add(const std::string& name, const std::string& key);
    /// False if `from` is missing or `to` already exists.
    bool rename(const std::string& from, const std::string& to);
    bool remove(const std::string& name);
    const ApiKey* get(const std::string& name) const;
    /// Wipes and forgets every key (a dialog that is closing), and its origin.
    void clear();

    /// R12: the file this store was loaded from or last saved to by
    /// save_keys (key_vault.h), whether it existed then, and its exact bytes
    /// (wiped with the store). save_keys compares the file with it, under the
    /// store's lock, and refuses to replace a file changed since.
    struct Origin {
        std::filesystem::path file;
        bool present = false;
        std::string bytes;
    };
    const Origin& origin() const { return origin_; }
    /// Record the origin (key_vault does, after a load or a save); @p bytes is moved in.
    void set_origin(const std::filesystem::path& file, bool present, std::string bytes) const;

private:
    std::vector<ApiKey> keys_;
    mutable Origin origin_;   // bookkeeping of where the keys came from; save_keys is const
};

/// The first of `start_dir` and its ancestors holding a CMakeLists.txt that
/// declares `project(castlemist` (the checkout root for a dev build); otherwise
/// `start_dir` itself (a packaged release).
std::filesystem::path find_castlemist_root(const std::filesystem::path& start_dir);

/// find_castlemist_root(<this exe's directory>) / "api_keys.json".
std::filesystem::path default_key_file();

namespace detail {

/// R12 M4: how reading a key file went. Absent only when Windows reports that the
/// file, or a folder on its path, does not exist (ERROR_FILE_NOT_FOUND,
/// ERROR_PATH_NOT_FOUND); every other failure (access, sharing, I/O, a directory
/// at that name, the test seam) is Failed, never taken for "no keys".
enum class KeyFileRead { Absent, Read, Failed };
/// Read the whole of @p file into @p bytes (opened with full sharing). Failed sets
/// @p error ("cannot read <file>: <why>").
KeyFileRead read_key_file(const std::filesystem::path& file, std::string& bytes, std::string& error);
/// The same distinction without reading: Present, Absent, or Unknown with @p error.
enum class KeyFilePresence { Absent, Present, Unknown };
KeyFilePresence key_file_presence(const std::filesystem::path& file, std::string& error);
/// Read everything left in the open file @p handle (a Win32 HANDLE) into @p bytes;
/// false with the Win32 error in @p code.
bool read_key_handle(void* handle, std::string& bytes, unsigned long& code);
/// The text of Win32 error @p code.
std::string win32_message(unsigned long code);

/// R12 test seam: points in the key store and key vault where a test can make a file lookup
/// fail or change a file at an exact moment.
enum class KeyFileStep {
    Lookup,               ///< a key file is looked up or opened; non-zero: fail with that Win32 error
    BeforePlainDelete,    ///< delete_plain_key_file compared both files and is about to delete
    AfterImportPublish,   ///< import_plain_keys published the new protected store
};
/// Set (or, with nullptr, clear) the hook; it runs with the step and the file's path. Only
/// Lookup's return value is used. Thread-safe. For tests only.
void set_key_file_test_hook(std::function<unsigned long(KeyFileStep, const std::filesystem::path&)> hook);
/// Run the hook, if any; 0 when there is none.
unsigned long key_file_test_hook(KeyFileStep step, const std::filesystem::path& p);

} // namespace detail

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_KEY_STORE_H
