/// @file
/// @brief The shell's direct Win32 needs (shell_win32.h).

#include "shell_win32.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

// The PNG writer, private to this file (as src/ripper/vrchat.cpp has its own).
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace castlemist::shell {

std::string to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring to_wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool make_window_opaque(HWND top) {
    // Resolved at run time, as the classic window does with DwmSetWindowAttribute
    // (dwmapi is not linked: CMakeLists.txt). The struct is DWM_BLURBEHIND.
    struct BlurBehind {
        DWORD flags;
        BOOL enable;
        HRGN region;
        BOOL transition_on_maximized;
    };
    using Fn = HRESULT(WINAPI*)(HWND, const BlurBehind*);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return false;
    const auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmEnableBlurBehindWindow")));
    if (!fn) return false;
    const BlurBehind off{0x1 /* DWM_BB_ENABLE */, FALSE, nullptr, FALSE};
    return SUCCEEDED(fn(top, &off));
}

void set_window_icon(HWND top) {
    HINSTANCE exe = GetModuleHandleW(nullptr);
    const auto load = [&](int cx, int cy) {
        return reinterpret_cast<LPARAM>(LoadImageW(exe, MAKEINTRESOURCEW(1), IMAGE_ICON, cx, cy, LR_SHARED));
    };
    if (const LPARAM big = load(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON)))
        SendMessageW(top, WM_SETICON, ICON_BIG, big);
    if (const LPARAM small_icon = load(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON)))
        SendMessageW(top, WM_SETICON, ICON_SMALL, small_icon);
}

bool copy_text(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    bool ok = false;
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* p = GlobalLock(h)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(h);
            ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
        }
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

std::string icon_font_family() {
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Segoe Fluent Icons");
    bool found = false;
    HDC dc = GetDC(nullptr);
    EnumFontFamiliesExW(
        dc, &lf,
        [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int {
            *reinterpret_cast<bool*>(p) = true;
            return 0;
        },
        reinterpret_cast<LPARAM>(&found), 0);
    ReleaseDC(nullptr, dc);
    return found ? "Segoe Fluent Icons" : "Segoe MDL2 Assets";
}

std::vector<HWND> tool_windows(HWND top) {
    struct Ctx {
        HWND top;
        std::vector<HWND> out;
    } ctx{top, {}};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM p) -> BOOL {
            auto& c = *reinterpret_cast<Ctx*>(p);
            if (h == c.top || !IsWindowVisible(h)) return TRUE;
            RECT r{};
            GetWindowRect(h, &r);
            if (r.right - r.left < 240 || r.bottom - r.top < 160) return TRUE;  // tooltips, IME, drop shadows
            if (!(GetWindowLongW(h, GWL_STYLE) & WS_CAPTION)) return TRUE;
            c.out.push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    return ctx.out;
}

namespace {

/// A 24- or 32-bit uncompressed BMP (what the renderers' save_screenshot write) as RGBA.
bool read_bmp(const std::string& path, std::vector<uint8_t>& rgba, int& w, int& h) {
    std::ifstream f(path, std::ios::binary);
    const std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M') return false;
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, &b[o], 4); return v; };
    auto i32 = [&](size_t o) { int32_t v; std::memcpy(&v, &b[o], 4); return v; };
    const uint32_t off = u32(10);
    w = i32(18);
    const int32_t hh = i32(22);
    uint16_t bpp = 0, compression = 0;
    std::memcpy(&bpp, &b[28], 2);
    std::memcpy(&compression, &b[30], 2);
    if (w <= 0 || hh == 0 || (bpp != 24 && bpp != 32) || (compression != 0 && compression != 3)) return false;
    h = hh < 0 ? -hh : hh;
    const size_t px = bpp / 8, stride = (static_cast<size_t>(w) * px + 3) & ~size_t(3);
    if (off + stride * h > b.size()) return false;
    rgba.assign(static_cast<size_t>(w) * h * 4, 255);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = &b[off + stride * static_cast<size_t>(hh < 0 ? y : h - 1 - y)];
        for (int x = 0; x < w; ++x) {
            uint8_t* d = &rgba[(static_cast<size_t>(y) * w + x) * 4];
            d[0] = row[x * px + 2];
            d[1] = row[x * px + 1];
            d[2] = row[x * px + 0];
        }
    }
    return true;
}

} // namespace

bool save_window_png(HWND window, const std::string& path, const std::vector<Overlay>& overlays) {
    RECT r{};
    if (!GetWindowRect(window, &r)) return false;
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bmp);
    // DWM's copy of the window, so another window over it does not matter. With
    // PW_RENDERFULLCONTENT it holds the D3D surfaces of the child windows too.
    constexpr UINT kRenderFullContent = 0x00000002;  // PW_RENDERFULLCONTENT
    BOOL ok = PrintWindow(window, mem, kRenderFullContent);
    if (!ok) ok = BitBlt(mem, 0, 0, w, h, screen, r.left, r.top, SRCCOPY | CAPTUREBLT);
    GdiFlush();
    bool written = false;
    if (ok && bits) {
        std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
        const uint8_t* src = static_cast<const uint8_t*>(bits);
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
            rgba[i * 4 + 0] = src[i * 4 + 2];
            rgba[i * 4 + 1] = src[i * 4 + 1];
            rgba[i * 4 + 2] = src[i * 4 + 0];
            rgba[i * 4 + 3] = 255;
        }
        for (const Overlay& o : overlays) {
            std::vector<uint8_t> px;
            int ow = 0, oh = 0;
            if (!read_bmp(o.bmp_path, px, ow, oh)) continue;
            const int ox = o.screen.left - r.left, oy = o.screen.top - r.top;
            for (int y = 0; y < oh; ++y)
                for (int x = 0; x < ow; ++x) {
                    const int tx = ox + x, ty = oy + y;
                    if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
                    std::memcpy(&rgba[(static_cast<size_t>(ty) * w + tx) * 4], &px[(static_cast<size_t>(y) * ow + x) * 4], 4);
                }
            DeleteFileA(o.bmp_path.c_str());
        }
        written = stbi_write_png(path.c_str(), w, h, 4, rgba.data(), w * 4) != 0;
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return written;
}

bool save_png_rgba(const std::string& path, int w, int h, const std::vector<uint8_t>& rgba) {
    if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t>(w) * h * 4) return false;
    return stbi_write_png(path.c_str(), w, h, 4, rgba.data(), w * 4) != 0;
}

} // namespace castlemist::shell
