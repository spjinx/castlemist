/// @file
/// @brief The bytes of a picture file, or of the picture in the clipboard (castlemist/ui/shell_dye_helper.h).

#include "castlemist/ui/shell_dye_helper.h"

#include <shellapi.h>

#include <cstring>
#include <filesystem>
#include <fstream>

namespace castlemist::ui::shell {

namespace {

constexpr size_t kMostBytes = 256u << 20;   // of a picture file

std::vector<uint8_t> clipboard_bytes(UINT format) {
    const HANDLE h = format ? GetClipboardData(format) : nullptr;
    const auto* p = h ? static_cast<const uint8_t*>(GlobalLock(h)) : nullptr;
    if (!p) return {};
    std::vector<uint8_t> out;
    if (const SIZE_T n = GlobalSize(h); n && n <= kMostBytes) out.assign(p, p + n);
    GlobalUnlock(h);
    return out;
}

} // namespace

std::vector<uint8_t> picture_file_bytes(const std::wstring& path) {
    const std::filesystem::path file(path);
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || !size || size > kMostBytes) return {};
    std::vector<uint8_t> out(static_cast<size_t>(size));
    std::ifstream f(file, std::ios::binary);
    if (!f.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()))) return {};
    return out;
}

std::vector<uint8_t> bmp_of_dib(const std::vector<uint8_t>& dib) {
    BITMAPINFOHEADER h{};
    if (dib.size() < sizeof h) return {};
    std::memcpy(&h, dib.data(), sizeof h);
    if (h.biSize < sizeof h || h.biSize > dib.size() || h.biClrUsed > 256) return {};
    size_t offset = h.biSize;
    if (h.biSize == sizeof h && h.biCompression == BI_BITFIELDS) offset += 12;
    offset += 4 * static_cast<size_t>(h.biClrUsed || h.biBitCount > 8 ? h.biClrUsed : 1u << h.biBitCount);
    if (offset >= dib.size()) return {};
    BITMAPFILEHEADER f{};
    f.bfType = 0x4D42;   // "BM"
    f.bfSize = static_cast<DWORD>(sizeof f + dib.size());
    f.bfOffBits = static_cast<DWORD>(sizeof f + offset);
    std::vector<uint8_t> out(sizeof f + dib.size());
    std::memcpy(out.data(), &f, sizeof f);
    std::memcpy(out.data() + sizeof f, dib.data(), dib.size());
    return out;
}

std::vector<uint8_t> clipboard_picture(HWND owner) {
    if (!OpenClipboard(owner)) return {};
    std::vector<uint8_t> out = clipboard_bytes(RegisterClipboardFormatW(L"PNG"));
    if (out.empty()) out = bmp_of_dib(clipboard_bytes(CF_DIBV5));
    if (out.empty()) out = bmp_of_dib(clipboard_bytes(CF_DIB));
    std::wstring file;
    if (out.empty())
        if (const auto drop = static_cast<HDROP>(GetClipboardData(CF_HDROP)); drop && DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0)) {
            file.resize(DragQueryFileW(drop, 0, nullptr, 0) + 1);
            file.resize(DragQueryFileW(drop, 0, file.data(), static_cast<UINT>(file.size())));
        }
    CloseClipboard();
    return file.empty() ? out : picture_file_bytes(file);
}

} // namespace castlemist::ui::shell
