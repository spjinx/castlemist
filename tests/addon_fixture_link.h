/// @file
/// @brief Makes a folder link (a junction, which needs no rights): the add-on tests and their add-on.
#pragma once

#include <windows.h>

#include <cstring>
#include <filesystem>
#include <string>

inline bool make_junction_to(const std::filesystem::path& link, const std::filesystem::path& to) {
    std::filesystem::create_directory(link);
    const HANDLE h = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const std::wstring shown = std::filesystem::path(to).make_preferred().wstring(), real = L"\\??\\" + shown;
    std::string data(16, '\0');
    const auto bytes = [](const std::wstring& s) { return std::string(reinterpret_cast<const char*>(s.c_str()), (s.size() + 1) * 2); };
    data += bytes(real) + bytes(shown);
    auto* head = reinterpret_cast<unsigned char*>(data.data());
    const DWORD tag = 0xA0000003;   // IO_REPARSE_TAG_MOUNT_POINT
    std::memcpy(head, &tag, 4);
    const auto put = [head](size_t at, size_t v) { head[at] = static_cast<unsigned char>(v), head[at + 1] = static_cast<unsigned char>(v >> 8); };
    put(4, data.size() - 8);
    put(8, 0), put(10, real.size() * 2), put(12, (real.size() + 1) * 2), put(14, shown.size() * 2);
    DWORD got = 0;
    const BOOL ok = DeviceIoControl(h, 0x900A4 /* FSCTL_SET_REPARSE_POINT */, data.data(), static_cast<DWORD>(data.size()), nullptr, 0, &got, nullptr);
    CloseHandle(h);
    return ok != FALSE;
}
