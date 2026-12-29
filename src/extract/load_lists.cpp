/// @file
/// @brief The game's load lists out of Local.dat (castlemist/extract/load_lists.h).
///
/// How the lists hang together is from upstream: Ridwan Hidayatullah (MIT), commits aa1986f
/// (src/db/manifest_import.cpp) and d171297 (src/ui/detail/manifest_lookup.h).

#include "castlemist/extract/load_lists.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <exception>
#include <unordered_set>

#include "castlemist/native/cmp_decompress_method0.hpp"

namespace castlemist::extract {
namespace {

using format::ManifestRead;

constexpr size_t kMaxListBytes = size_t(64) << 20;   // the largest list is under 6 MB

LoadListsStatus can_read(const std::filesystem::path& path) {
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_ACCESS_DENIED ? LoadListsStatus::InUse
                                                                                                    : LoadListsStatus::NotFound;
    }
    CloseHandle(h);
    return LoadListsStatus::Ok;
}

// A whole entry; empty when it is not there or does not unpack.
std::vector<uint8_t> read_file(Gw2Dat& dat, uint32_t file_id) {
    uint32_t base = 0, row = 0;
    if (!mft_row_of_file_id(dat, file_id, base, row)) return {};
    const MftData& e = dat.mft_data_list[row];
    if (e.size > kMaxListBytes || e.offset > dat.file_info.file_size || e.size > dat.file_info.file_size - e.offset) return {};
    try {
        auto bytes = cmp::decode_entry(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0, kMaxListBytes);
        return bytes;
    } catch (const std::exception&) {
        return {};
    }
}

void read_all(LoadLists& out, const std::filesystem::path& path, const std::atomic<bool>* stop) {
    Gw2Dat dat;
    try {
        const std::u8string name = path.u8string();
        load_dat_file(dat, std::string(name.begin(), name.end()));
    } catch (const std::exception&) {
        out.status = can_read(path);
        if (out.status == LoadListsStatus::Ok) out.status = LoadListsStatus::NotArchive;
        return;
    }
    if (!get_by_base_id(dat, kLoadListDirectory)) {
        out.status = LoadListsStatus::NoDirectory;
        return;
    }
    format::ManifestDirectory dir = format::read_manifest_directory(read_file(dat, kLoadListDirectory));
    if (dir.status != ManifestRead::Ok || dir.groups.empty()) {
        // In Gw2.dat this file id is another file.
        out.status = dir.status == ManifestRead::Newer         ? LoadListsStatus::Newer
                     : dir.status == ManifestRead::NotManifest ? LoadListsStatus::NoDirectory
                                                               : LoadListsStatus::Damaged;
        return;
    }
    out.build = dir.build;
    out.groups.reserve(dir.groups.size());
    std::unordered_set<uint32_t> seen;
    bool newer = false;
    for (format::ManifestGroup& head : dir.groups) {
        if (stop && *stop) {
            out.status = LoadListsStatus::Stopped;
            return;
        }
        LoadGroup g;
        g.head = std::move(head);
        // A list named twice, or the directory itself, is not a list of its own.
        if (g.head.file_id != kLoadListDirectory && seen.insert(g.head.file_id).second) {
            format::ManifestList list = format::read_manifest_list(read_file(dat, g.head.file_id));
            newer |= list.status == ManifestRead::Newer;
            if (list.status == ManifestRead::Ok && list.build == dir.build && list.files.size() <= kLoadListMaxFiles - out.file_count) {
                g.ok = true;
                g.files = std::move(list.files);
                g.streams = std::move(list.streams);
                for (const format::ManifestFile& f : g.files) g.bytes += f.size;
                out.file_count += g.files.size();
            }
        }
        out.unread += !g.ok;
        out.groups.push_back(std::move(g));
    }
    out.status = out.unread < out.groups.size() ? LoadListsStatus::Ok : newer ? LoadListsStatus::Newer : LoadListsStatus::Damaged;
}

} // namespace

LoadLists read_load_lists(const std::filesystem::path& local_dat, const std::atomic<bool>* stop) {
    LoadLists out;
    std::error_code ec;
    if (local_dat.empty() || std::filesystem::is_directory(local_dat, ec)) return out;
    out.status = can_read(local_dat);
    if (out.status != LoadListsStatus::Ok) return out;
    try {
        read_all(out, local_dat, stop);
    } catch (const std::exception&) {   // out of memory
        out.status = LoadListsStatus::Damaged;
    }
    if (out.status != LoadListsStatus::Ok) {
        const LoadListsStatus why = out.status;
        out = {};
        out.status = why;
    }
    return out;
}

std::string load_lists_message(LoadListsStatus status) {
    switch (status) {
    case LoadListsStatus::Ok:
    case LoadListsStatus::Stopped: return {};
    case LoadListsStatus::NotFound:
        return "Local.dat was not found. The game makes it the first time it runs. If yours is in another place, choose it here.";
    case LoadListsStatus::InUse:
        return "Another program holds Local.dat, most likely the game. Close the game and try again.";
    case LoadListsStatus::NotArchive:
        return "This file cannot be read as the game's Local.dat. If the game is running it may be writing it: close the game and try again.";
    case LoadListsStatus::NoDirectory:
        return "This file has no load lists. Choose Local.dat, not Gw2.dat. If it is Local.dat, start the game once and close it.";
    case LoadListsStatus::Newer:
        return "The game's load lists have a newer form that this version of Castlemist cannot read yet.";
    case LoadListsStatus::Damaged:
        return "The load lists in Local.dat are damaged or half written. Close the game and try again. If that does not help, start the game once: it repairs the file.";
    }
    return {};
}

std::filesystem::path default_local_dat() {
    PWSTR p = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &p)) && p)
        out = std::filesystem::path(p) / L"Guild Wars 2" / L"Local.dat";
    CoTaskMemFree(p);
    return out;
}

FileTable::FileTable(std::span<const MftFileIdData> ids, size_t rows) {
    constexpr uint32_t kTable = 1u << 25;   // 4 million is the highest id today
    uint32_t top = 0;
    for (const MftFileIdData& p : ids)
        if (p.file_id < kTable) top = std::max(top, p.file_id);
    base_.assign(ids.empty() ? 0 : size_t(top) + 1, 0);
    for (const MftFileIdData& p : ids) {
        if (!p.file_id || p.base_id > rows) continue;
        if (p.file_id < kTable) base_[p.file_id] = p.base_id;
        else beyond_.push_back(p);
    }
}

uint32_t FileTable::beyond(uint32_t file_id) const {
    const auto it = std::ranges::lower_bound(beyond_, file_id, {}, &MftFileIdData::file_id);
    return it != beyond_.end() && it->file_id == file_id ? it->base_id : 0;
}

std::vector<Coverage> load_list_coverage(const LoadLists& lists, const FileTable& table) {
    std::vector<Coverage> out;
    out.reserve(lists.groups.size());
    for (const LoadGroup& g : lists.groups) {
        Coverage c;
        for (const format::ManifestFile& f : g.files) {
            if (table.base(f.file_id)) ++c.found;
            else c.other_version += table.base(f.asset_id) != 0;
        }
        out.push_back(c);
    }
    return out;
}

bool language_not_installed(const LoadLists& lists, const std::vector<Coverage>& coverage, size_t at) {
    if (at >= lists.groups.size() || coverage.size() != lists.groups.size()) return false;
    const LoadGroup& g = lists.groups[at];
    if (!g.head.language() || g.files.empty() || coverage[at].found || coverage[at].other_version) return false;
    for (size_t i = 0; i < lists.groups.size(); ++i) {
        const LoadGroup& other = lists.groups[i];
        if (other.head.flags == g.head.flags && !other.files.empty() && coverage[i].found == other.files.size()) return true;
    }
    return false;
}

std::vector<size_t> groups_with(const LoadLists& lists, std::span<const uint32_t> file_ids) {
    std::vector<size_t> out;
    if (file_ids.empty()) return out;
    const auto wanted = [&](uint32_t id) { return id && std::ranges::find(file_ids, id) != file_ids.end(); };
    for (size_t i = 0; i < lists.groups.size(); ++i)
        if (std::ranges::any_of(lists.groups[i].files, [&](const auto& f) { return wanted(f.file_id) || wanted(f.asset_id); })) out.push_back(i);
    return out;
}

} // namespace castlemist::extract
