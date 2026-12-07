#include "castlemist/character/key_store.h"

#include "castlemist/character/key_source.h"
#include "castlemist/core/write_atomic.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <mutex>
#include <system_error>

#include <nlohmann/json.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace castlemist::character {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

bool read_file(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

void wipe_keys(std::vector<ApiKey>& keys) {
    for (ApiKey& k : keys) secure_wipe(k.key);
    keys.clear();
}

// Every "key" string in @p arr, an array of {"name","key"} objects.
void wipe_json_key_array(json& arr) {
    if (!arr.is_array()) return;
    for (json& k : arr)
        if (k.is_object() && k.contains("key") && k["key"].is_string()) secure_wipe(k["key"].get_ref<std::string&>());
}

// The parsed or built JSON holds its own copy of every key.
void wipe_json_keys(json& j) {
    if (!j.is_object() || !j.contains("keys")) return;
    wipe_json_key_array(j["keys"]);
}

// R12: wipe on every way out of a scope, an exception included.
struct JsonWipe {
    json& j;
    ~JsonWipe() {
        wipe_json_keys(j);
        wipe_json_key_array(j);
    }
};
struct KeysWipe {
    std::vector<ApiKey>& v;
    ~KeysWipe() { wipe_keys(v); }
};

bool absent_error(DWORD e) { return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND; }

} // namespace

KeyStore::~KeyStore() {
    wipe_keys(keys_);
    secure_wipe(origin_.bytes);
}

void KeyStore::clear() {
    wipe_keys(keys_);
    secure_wipe(origin_.bytes);
    origin_ = Origin{};
}

void KeyStore::set_origin(const fs::path& file, bool present, std::string bytes) const {
    secure_wipe(origin_.bytes);
    origin_.file = file;
    origin_.present = present;
    origin_.bytes = std::move(bytes);
    secure_wipe(bytes);   // a short string is copied, not moved
}

bool KeyStore::load(const fs::path& file, std::string* error) {
    std::string text, why;
    WipeOnExit wipe_text(text);
    switch (detail::read_key_file(file, text, why)) {
    case detail::KeyFileRead::Absent:
        clear();
        set_origin(file, false, {});
        return true;
    case detail::KeyFileRead::Failed:
        if (error) *error = why;
        return false;
    case detail::KeyFileRead::Read: break;
    }
    std::string bytes = text;   // the origin (R12); wiped with the store
    WipeOnExit wipe_bytes(bytes);
    if (!from_json_text(text, file.string(), error)) return false;
    set_origin(file, true, std::move(bytes));
    return true;
}

bool KeyStore::from_json_text(std::string& text, const std::string& source, std::string* error) {
    WipeOnExit wipe_text(text);   // R12: also when parsing throws (an allocation failure)
    json j = json::parse(text, nullptr, false);
    JsonWipe wipe_j{j};
    secure_wipe(text);
    if (j.is_discarded() || !j.is_object() || !j.contains("keys") || !j["keys"].is_array()) {
        if (error) *error = source + " is not a valid key file (expected {\"keys\":[...]})";
        return false;
    }
    std::vector<ApiKey> parsed;
    KeysWipe wipe_parsed{parsed};
    for (const json& k : j["keys"]) {
        if (!k.is_object() || !k.contains("name") || !k["name"].is_string() || !k.contains("key") ||
            !k["key"].is_string()) {
            if (error) *error = source + ": every key needs a string \"name\" and \"key\"";
            return false;
        }
        parsed.push_back({k["name"].get<std::string>(), k["key"].get<std::string>()});
    }
    keys_.swap(parsed);   // the old keys are wiped with `parsed`
    return true;
}

std::string KeyStore::to_json_text() const {
    json arr = json::array();
    JsonWipe wipe_arr{arr};   // R12: also when building throws
    for (const ApiKey& k : keys_) arr.push_back({{"name", k.name}, {"key", k.key}});
    json j = json::object();
    JsonWipe wipe_j{j};
    j["keys"] = std::move(arr);   // moved, not copied: wipe_j reaches the only copy
    // R12: no unwiped temporary: dump() into one buffer, copied once into a buffer of the final
    // size (so appending the newline never reallocates), and the first one wiped.
    std::string body = j.dump(2);
    WipeOnExit wipe_body(body);
    std::string text;
    text.reserve(body.size() + 1);
    text.append(body);
    text.push_back('\n');
    return text;
}

bool KeyStore::save(const fs::path& file, std::string* error) const {
    // The shared atomic writer (core/write_atomic.h, T09b-F05): a failed save leaves the previous
    // file whole instead of truncated.
    std::string text = to_json_text();
    WipeOnExit wipe_text(text);
    std::string why;
    // R10: the replacement keeps the key file's DACL from creation on, so a file the user
    // restricted is never readable under the folder's defaults.
    core::WriteAtomicOptions opts;
    opts.keep_security = true;
    if (core::write_atomic(file, text, why, opts)) return true;
    if (error) *error = "cannot write " + file.string() + ": " + why;
    return false;
}

void KeyStore::add(const std::string& name, const std::string& key) {
    for (ApiKey& k : keys_) {
        if (k.name == name) {
            secure_wipe(k.key);
            k.key = key;
            return;
        }
    }
    keys_.push_back({name, key});
}

bool KeyStore::rename(const std::string& from, const std::string& to) {
    if (get(to)) return false;
    for (ApiKey& k : keys_) {
        if (k.name == from) { k.name = to; return true; }
    }
    return false;
}

bool KeyStore::remove(const std::string& name) {
    auto it = std::find_if(keys_.begin(), keys_.end(), [&](const ApiKey& k) { return k.name == name; });
    if (it == keys_.end()) return false;
    secure_wipe(it->key);
    keys_.erase(it);
    return true;
}

const ApiKey* KeyStore::get(const std::string& name) const {
    for (const ApiKey& k : keys_) {
        if (k.name == name) return &k;
    }
    return nullptr;
}

fs::path find_castlemist_root(const fs::path& start_dir) {
    for (fs::path d = start_dir; !d.empty(); d = d.parent_path()) {
        std::string text;
        if (read_file(d / "CMakeLists.txt", text) && text.find("project(castlemist") != std::string::npos)
            return d;
        if (d == d.parent_path()) break;  // filesystem root
    }
    return start_dir;
}

fs::path default_key_file() {
    wchar_t exe[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    return find_castlemist_root(fs::path(exe).parent_path()) / "api_keys.json";
}

namespace detail {

std::string win32_message(unsigned long code) {
    return std::error_code(static_cast<int>(code), std::system_category()).message();
}

bool read_key_handle(void* handle, std::string& bytes, unsigned long& code) {
    bytes.clear();
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size)) {
        code = GetLastError();
        return false;
    }
    if (size.QuadPart < 0 || size.QuadPart > (64ll << 20)) {   // a key file is a few KB
        code = ERROR_FILE_TOO_LARGE;
        return false;
    }
    bytes.resize(static_cast<size_t>(size.QuadPart));   // one buffer, never grown (wiped by the caller)
    size_t got = 0;
    while (got < bytes.size()) {
        DWORD n = 0;
        if (!ReadFile(handle, bytes.data() + got, static_cast<DWORD>(bytes.size() - got), &n, nullptr)) {
            code = GetLastError();
            return false;
        }
        if (n == 0) break;   // shorter than its size said: what is there
        got += n;
    }
    bytes.resize(got);
    return true;
}

KeyFileRead read_key_file(const fs::path& file, std::string& bytes, std::string& error) {
    bytes.clear();
    DWORD e = key_file_test_hook(KeyFileStep::Lookup, file);
    HANDLE h = INVALID_HANDLE_VALUE;
    if (e == 0) {
        h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) e = GetLastError();
    }
    if (h == INVALID_HANDLE_VALUE) {
        if (absent_error(e)) return KeyFileRead::Absent;
        error = "cannot read " + file.string() + ": " + win32_message(e);
        return KeyFileRead::Failed;
    }
    unsigned long code = 0;
    const bool ok = read_key_handle(h, bytes, code);
    CloseHandle(h);
    if (ok) return KeyFileRead::Read;
    secure_wipe(bytes);
    error = "cannot read " + file.string() + ": " + win32_message(code);
    return KeyFileRead::Failed;
}

KeyFilePresence key_file_presence(const fs::path& file, std::string& error) {
    DWORD e = key_file_test_hook(KeyFileStep::Lookup, file);
    if (e == 0) {
        if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) return KeyFilePresence::Present;
        e = GetLastError();
    }
    if (absent_error(e)) return KeyFilePresence::Absent;
    error = "cannot look up " + file.string() + ": " + win32_message(e);
    return KeyFilePresence::Unknown;
}

namespace {
std::mutex g_hook_mutex;
std::function<unsigned long(KeyFileStep, const fs::path&)> g_hook;
} // namespace

void set_key_file_test_hook(std::function<unsigned long(KeyFileStep, const fs::path&)> hook) {
    std::lock_guard<std::mutex> lock(g_hook_mutex);
    g_hook = std::move(hook);
}

unsigned long key_file_test_hook(KeyFileStep step, const fs::path& p) {
    std::function<unsigned long(KeyFileStep, const fs::path&)> h;
    {
        std::lock_guard<std::mutex> lock(g_hook_mutex);
        h = g_hook;
    }
    return h ? h(step, p) : 0;
}
} // namespace detail

} // namespace castlemist::character
