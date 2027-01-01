/// @file
/// @brief The screenshot folder (detail/picture_folder.h).

#include "detail/picture_folder.h"

#include <shlobj.h>

#include <algorithm>
#include <cwctype>
#include <memory>

#include "castlemist/format/picture_compare.h"
#include "castlemist/world/live_moments.h"

namespace castlemist::ui {
namespace {

uint64_t ticks(const FILETIME& f) { return static_cast<uint64_t>(f.dwHighDateTime) << 32 | f.dwLowDateTime; }

bool picture_name(const std::wstring& name) {
    const size_t dot = name.rfind(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring e = name.substr(dot + 1);
    for (wchar_t& c : e) c = static_cast<wchar_t>(std::towlower(c));
    return e == L"jpg" || e == L"jpeg" || e == L"bmp" || e == L"png";
}

} // namespace

std::filesystem::path game_screens_folder() {
    PWSTR p = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DONT_VERIFY, nullptr, &p))) out = std::filesystem::path(p) / L"Guild Wars 2" / L"Screens";
    CoTaskMemFree(p);
    return out;
}

double picture_file_time(const std::filesystem::path& file) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &d)) return 0;
    return castlemist::world::picture_time(castlemist::world::unix_from_file_time(ticks(d.ftCreationTime)),
                                           castlemist::world::unix_from_file_time(ticks(d.ftLastWriteTime)));
}

std::vector<uint8_t> read_finished_picture(const std::filesystem::path& file) {
    // Others may only read meanwhile: this fails while the game still has it open for writing.
    const HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    const std::unique_ptr<void, decltype(&CloseHandle)> close(f, &CloseHandle);
    LARGE_INTEGER size{};
    constexpr int64_t kMost = int64_t{1} << 30;
    if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 || size.QuadPart > kMost) return {};
    std::vector<uint8_t> out(static_cast<size_t>(size.QuadPart));
    for (size_t at = 0; at < out.size();) {
        DWORD got = 0;
        if (!ReadFile(f, out.data() + at, static_cast<DWORD>(std::min<size_t>(out.size() - at, 1u << 24)), &got, nullptr) || !got) return {};
        at += got;
    }
    if (!castlemist::img::picture_finished(out)) out.clear();
    return out;
}

PictureFolder::PictureFolder(std::filesystem::path folder) : folder_(std::move(folder)) { open(true); }

PictureFolder::~PictureFolder() {
    if (watch_ != INVALID_HANDLE_VALUE) FindCloseChangeNotification(watch_);
}

bool PictureFolder::list(Files& out) const {
    WIN32_FIND_DATAW d{};
    const HANDLE h = FindFirstFileExW((folder_ / L"*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && picture_name(d.cFileName)) out.emplace(d.cFileName, ticks(d.ftLastWriteTime));
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return true;
}

void PictureFolder::open(bool with_what_is_there) {
    if (folder_.empty()) return;
    // The watch first: a file between the two is then in the list, and one after it wakes the watch.
    watch_ = FindFirstChangeNotificationW(folder_.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE);
    if (watch_ != INVALID_HANDLE_VALUE && with_what_is_there) list(seen_);
}

std::vector<NewPicture> PictureFolder::poll(double now) {
    std::vector<NewPicture> out;
    bool look = false;
    if (!there()) {
        open(false);   // made after the start: all that is in it is new
        look = there();
    } else if (WaitForSingleObject(watch_, 0) == WAIT_OBJECT_0) {
        look = true;
        if (!FindNextChangeNotification(watch_)) {   // the folder went away
            FindCloseChangeNotification(watch_);
            watch_ = INVALID_HANDLE_VALUE;
        }
    }
    if (look) {
        Files is;
        if (list(is)) {
            for (const auto& [name, written] : is)
                if (const auto was = seen_.find(name); was == seen_.end() || was->second != written) waiting_.try_emplace(name, now);
            for (auto w = waiting_.begin(); w != waiting_.end();) w = is.count(w->first) ? std::next(w) : waiting_.erase(w);
            seen_ = std::move(is);
        }
    }
    for (auto w = waiting_.begin(); w != waiting_.end();) {
        NewPicture p;
        p.path = folder_ / w->first;
        p.bytes = read_finished_picture(p.path);
        if (p.bytes.empty() && now - w->second < kPictureGiveUp) {
            ++w;
            continue;
        }
        p.time = picture_file_time(p.path);
        WIN32_FILE_ATTRIBUTE_DATA d{};   // its last write came after the list was read: it is no new picture
        if (GetFileAttributesExW(p.path.c_str(), GetFileExInfoStandard, &d)) seen_[w->first] = ticks(d.ftLastWriteTime);
        out.push_back(std::move(p));
        w = waiting_.erase(w);
    }
    std::sort(out.begin(), out.end(), [](const NewPicture& a, const NewPicture& b) { return a.time < b.time; });
    return out;
}

} // namespace castlemist::ui
