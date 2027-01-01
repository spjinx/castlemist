/// @file
/// @brief castlemist/addon/folders.h.

#include "castlemist/addon/folders.h"

#include "castlemist/core/long_path.h"
#include "castlemist/core/sha256.h"
#include "castlemist/core/write_atomic.h"
#include "json_in.h"

#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <fstream>

namespace castlemist::addon {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr size_t kAddonsMost = 200;

std::string utf8(const fs::path& p) {
    const std::u8string s = p.generic_u8string();
    return {s.begin(), s.end()};
}

struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
    explicit operator bool() const { return h != INVALID_HANDLE_VALUE; }
};

/// @p path itself, a link not followed.
Handle open_itself(const fs::path& path, DWORD access) {
    return Handle(CreateFileW(core::long_path(path).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr));
}

std::wstring final_path(HANDLE h) {
    std::wstring out(512, L'\0');
    for (;;) {
        const DWORD n = GetFinalPathNameByHandleW(h, out.data(), static_cast<DWORD>(out.size()), FILE_NAME_NORMALIZED);
        if (n == 0) return {};
        if (n < out.size()) {
            out.resize(n);
            return out;
        }
        out.resize(n + 1);
    }
}

/// Calls @p each for everything directly in @p folder. False when the folder cannot be listed.
template <class Each>
bool each_in(const fs::path& folder, const Each& each) {
    WIN32_FIND_DATAW d;
    const HANDLE find = FindFirstFileW((core::long_path(folder, true) / L"*").c_str(), &d);
    if (find == INVALID_HANDLE_VALUE) return false;
    do {
        if (std::wcscmp(d.cFileName, L".") != 0 && std::wcscmp(d.cFileName, L"..") != 0) each(d);
    } while (FindNextFileW(find, &d));
    FindClose(find);
    return true;
}

bool is_link(DWORD attributes) { return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0; }
bool is_folder(DWORD attributes) { return (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0; }

void remove_one(const fs::path& path, DWORD attributes) {
    const fs::path p = core::long_path(path, true);
    if (attributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (is_folder(attributes)) RemoveDirectoryW(p.c_str());   // of a link: the link alone
    else DeleteFileW(p.c_str());
}

void remove_once(const fs::path& folder) {
    // No calls into itself: a folder of somebody else's can be thousands deep.
    std::vector<fs::path> folders{folder};
    for (size_t i = 0; i < folders.size(); ++i) {
        const fs::path here = folders[i];
        each_in(here, [&](const WIN32_FIND_DATAW& d) {
            if (is_folder(d.dwFileAttributes) && !is_link(d.dwFileAttributes)) folders.push_back(here / d.cFileName);
            else remove_one(here / d.cFileName, d.dwFileAttributes);
        });
    }
    for (size_t i = folders.size(); i-- > 0;) {
        const DWORD a = GetFileAttributesW(core::long_path(folders[i], true).c_str());
        if (a != INVALID_FILE_ATTRIBUTES) remove_one(folders[i], a);
    }
}

std::string hex(const std::array<uint8_t, 32>& digest) {
    static const char* const kDigits = "0123456789abcdef";
    std::string out;
    for (const uint8_t b : digest) out += kDigits[b >> 4], out += kDigits[b & 15];
    return out;
}

} // namespace

bool remove_tree(const fs::path& folder) {
    for (int attempt = 0; attempt < 20; ++attempt) {
        const DWORD a = GetFileAttributesW(core::long_path(folder, true).c_str());
        if (a == INVALID_FILE_ATTRIBUTES) return true;
        if (is_link(a) || !is_folder(a)) remove_one(folder, a);
        else remove_once(folder);
        if (GetFileAttributesW(core::long_path(folder, true).c_str()) == INVALID_FILE_ATTRIBUTES) return true;
        Sleep(50);   // a program that just ended lets go of its files a moment later
    }
    return false;
}

TreeSize tree_size(const fs::path& folder, size_t most_files) {
    TreeSize total;
    std::vector<fs::path> folders{folder};
    for (size_t i = 0; i < folders.size() && total.files < most_files; ++i) {
        const fs::path here = folders[i];
        each_in(here, [&](const WIN32_FIND_DATAW& d) {
            if (total.files >= most_files) return;
            ++total.files;
            if (is_link(d.dwFileAttributes)) return;
            if (is_folder(d.dwFileAttributes)) return folders.push_back(here / d.cFileName);
            // Of a file that is still written the folder has an old size: ask the file itself.
            const Handle file = open_itself(here / d.cFileName, FILE_READ_ATTRIBUTES);
            LARGE_INTEGER size{};
            if (!file || !GetFileSizeEx(file.h, &size)) size.HighPart = static_cast<LONG>(d.nFileSizeHigh), size.LowPart = d.nFileSizeLow;
            total.bytes += static_cast<uint64_t>(size.QuadPart);
        });
    }
    return total;
}

bool read_plain_file(const fs::path& folder, const fs::path& name, uint64_t most, std::vector<uint8_t>& out, std::string& why) {
    out.clear();
    const Handle dir = open_itself(folder, FILE_READ_ATTRIBUTES);
    const Handle file = open_itself(folder / name, GENERIC_READ);
    BY_HANDLE_FILE_INFORMATION in_dir{}, in_file{};
    if (!dir || !GetFileInformationByHandle(dir.h, &in_dir) || !file || !GetFileInformationByHandle(file.h, &in_file)) {
        why = "it cannot be opened";
        return false;
    }
    if (is_link(in_dir.dwFileAttributes) || is_link(in_file.dwFileAttributes) || is_folder(in_file.dwFileAttributes) ||
        in_file.nNumberOfLinks > 1) {
        why = "it is a link, not a file";
        return false;
    }
    // Where it really lies: nothing on the way there may lead out of the folder.
    const std::wstring base = final_path(dir.h), at = final_path(file.h);
    if (base.empty() || at.size() <= base.size() + 1 || at[base.size()] != L'\\' ||
        CompareStringOrdinal(at.c_str(), static_cast<int>(base.size()), base.c_str(), static_cast<int>(base.size()), TRUE) != CSTR_EQUAL) {
        why = "it is not in the folder";
        return false;
    }
    const uint64_t size = (static_cast<uint64_t>(in_file.nFileSizeHigh) << 32) | in_file.nFileSizeLow;
    if (size > most) {
        why = "it is too large (" + std::to_string(most / (1024 * 1024)) + " MB at most)";
        return false;
    }
    out.resize(static_cast<size_t>(size));
    size_t done = 0;
    while (done < out.size()) {
        DWORD got = 0;
        if (!ReadFile(file.h, out.data() + done, static_cast<DWORD>(std::min<size_t>(out.size() - done, 1u << 24)), &got, nullptr) || got == 0) {
            why = "it cannot be read";
            out.clear();
            return false;
        }
        done += got;
    }
    return true;
}

std::string fingerprint(const fs::path& folder, std::string& error, const fs::path& copy_to) {
    error.clear();
    const DWORD root = GetFileAttributesW(core::long_path(folder).c_str());
    if (root == INVALID_FILE_ATTRIBUTES || !is_folder(root)) {
        error = "The folder is not there.";
        return {};
    }
    if (is_link(root)) {
        error = "The folder is a link. Put the real folder here.";
        return {};
    }
    struct Item {
        std::string name;   // inside the folder, with '/'
        fs::path path;
    };
    std::vector<Item> files;
    std::vector<fs::path> folders{fs::path()};
    uint64_t bytes = 0;
    for (size_t i = 0; i < folders.size() && error.empty(); ++i) {
        const fs::path here = folders[i];
        const bool listed = each_in(folder / here, [&](const WIN32_FIND_DATAW& d) {
            const fs::path inside = here / d.cFileName;
            if (is_link(d.dwFileAttributes)) error = "There is a link in its folder: " + utf8(inside) + ".";
            else if (is_folder(d.dwFileAttributes)) folders.push_back(inside);
            else {
                files.push_back({utf8(inside), inside});
                bytes += (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
            }
            if (files.size() + folders.size() > kFolderFilesMost) error = "It has too many files: " + std::to_string(kFolderFilesMost) + " at most.";
            else if (bytes > kFolderBytesMost) error = "It is too large: " + std::to_string(kFolderBytesMost / (1024 * 1024)) + " MB at most.";
        });
        if (!listed && error.empty()) error = "Its folder cannot be read.";
    }
    if (!error.empty()) return {};
    std::sort(files.begin(), files.end(), [](const Item& a, const Item& b) { return a.name < b.name; });

    std::error_code ec;
    if (!copy_to.empty() && !fs::create_directory(core::long_path(copy_to), ec)) {
        error = "The add-on could not be copied.";
        return {};
    }
    core::Sha256 sum;
    const auto number = [&sum](uint64_t v) {
        uint8_t b[8];
        for (int i = 0; i < 8; ++i) b[i] = static_cast<uint8_t>(v >> (8 * i));
        sum.update(b, 8);
    };
    std::vector<uint8_t> data;
    for (const Item& f : files) {
        std::string why;
        // Each file by its own folder: a hard link is as good as a file here.
        const Handle file = open_itself(folder / f.path, GENERIC_READ);
        LARGE_INTEGER size{};
        BY_HANDLE_FILE_INFORMATION info{};
        bool ok = file && GetFileInformationByHandle(file.h, &info) && !is_link(info.dwFileAttributes) && GetFileSizeEx(file.h, &size) &&
                  static_cast<uint64_t>(size.QuadPart) <= kFolderBytesMost;
        if (ok) data.resize(static_cast<size_t>(size.QuadPart));
        for (size_t done = 0; ok && done < data.size();) {
            DWORD got = 0;
            ok = ReadFile(file.h, data.data() + done, static_cast<DWORD>(std::min<size_t>(data.size() - done, 1u << 24)), &got, nullptr) && got != 0;
            done += got;
        }
        if (!ok) {
            error = "A file of it cannot be read: " + f.name + ".";
            return {};
        }
        number(f.name.size());
        sum.update(f.name.data(), f.name.size());
        number(data.size());
        sum.update(data.data(), data.size());
        if (copy_to.empty()) continue;
        const fs::path to = core::long_path(copy_to / f.path);
        fs::create_directories(to.parent_path(), ec);
        const Handle out(CreateFileW(to.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        DWORD wrote = 0;
        if (!out || !WriteFile(out.h, data.data(), static_cast<DWORD>(data.size()), &wrote, nullptr) || wrote != data.size()) {
            error = "The add-on could not be copied.";
            return {};
        }
    }
    return hex(sum.finish());
}

// ------------------------------------------------------------ the switches --

Switches::Switches(fs::path file) : file_(std::move(file)) {
    std::string text(1024 * 1024, '\0'), why;
    std::ifstream in(core::long_path(file_), std::ios::binary);
    if (!in) return;
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(in.gcount()));
    const auto j = read_json(text, why);
    if (!j || !j->is_object()) return;
    const auto on = j->find("on");
    if (on == j->end() || !on->is_object()) return;
    for (const auto& [id, hash] : on->items())
        if (hash.is_string() && hash.get_ref<const std::string&>().size() == 64) on_[id] = hash.get<std::string>();
}

std::string Switches::on_with(const std::string& id) const {
    const auto it = on_.find(id);
    return it == on_.end() ? std::string() : it->second;
}

bool Switches::set(const std::string& id, const std::string& fingerprint, std::string& error) {
    std::map<std::string, std::string> next = on_;
    if (fingerprint.empty()) next.erase(id);
    else next[id] = fingerprint;
    std::error_code ec;
    fs::create_directories(file_.parent_path(), ec);
    const std::string text = json{{"on", next}}.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
    if (!core::write_atomic(file_, text, error)) return false;
    on_ = std::move(next);
    return true;
}

// ---------------------------------------------------------------- the list --

Listed look_at(const fs::path& folder, const Switches* switches) {
    Listed l;
    l.folder = folder;
    l.id = utf8(folder.filename());
    const auto broken = [&l](std::string why) {
        l.state = State::Broken;
        l.why = std::move(why);
        return l;
    };
    const DWORD a = GetFileAttributesW(core::long_path(folder).c_str());
    if (a == INVALID_FILE_ATTRIBUTES || !is_folder(a)) return broken("The folder is not there.");
    if (is_link(a)) return broken("The folder is a link. Put the real folder here.");
    if (GetFileAttributesW(core::long_path(folder / "addon.json").c_str()) == INVALID_FILE_ATTRIBUTES)
        return broken("There is no addon.json in this folder.");
    std::vector<uint8_t> bytes;
    std::string why;
    if (!read_plain_file(folder, "addon.json", kManifestLimit, bytes, why)) return broken("addon.json does not read: " + why + ".");
    l.manifest = read_manifest({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, why);
    if (!l.manifest) return broken(why);
    const fs::path program = folder / fs::path(std::u8string(l.manifest->program.begin(), l.manifest->program.end()));
    const DWORD p = GetFileAttributesW(core::long_path(program).c_str());
    if (p == INVALID_FILE_ATTRIBUTES || is_folder(p)) return broken("Its program is not there: " + l.manifest->program + ".");
    const std::string was = switches ? switches->on_with(l.id) : std::string();
    if (was.empty()) return l;
    const std::string now = fingerprint(folder, why);
    if (now.empty()) return broken(why);
    l.state = now == was ? State::On : State::Changed;
    if (l.state == State::Changed) l.why = "Its files changed after you switched it on, so it is off again.";
    return l;
}

std::vector<Listed> list_addons(const fs::path& root, const Switches& switches) {
    std::vector<fs::path> folders;
    each_in(root, [&](const WIN32_FIND_DATAW& d) {
        if (is_folder(d.dwFileAttributes) && folders.size() < kAddonsMost) folders.push_back(root / d.cFileName);
    });
    std::sort(folders.begin(), folders.end());
    std::vector<Listed> out;
    for (const fs::path& f : folders) out.push_back(look_at(f, &switches));
    return out;
}

} // namespace castlemist::addon
