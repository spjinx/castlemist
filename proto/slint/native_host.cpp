#include "native_host.h"

#include <windowsx.h>

#include <cmath>

#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/info_panel.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace cmproto {
namespace {

constexpr wchar_t kHostClass[] = L"CmProtoSlintModelHost";

struct Drag {
    bool on = false;
    POINT last{};
} g_drag;

// The same input as the main app's model surface (ui/window_proc.cpp
// ModelWndProc): left-drag orbits, the wheel zooms.
LRESULT CALLBACK host_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        castlemist::render::render();
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEWHEEL: {
        const int notches = GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA;
        castlemist::render::zoom(std::pow(0.9f, static_cast<float>(notches)));
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        g_drag.on = true;
        g_drag.last = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        return 0;
    case WM_MOUSEMOVE:
        if (g_drag.on) {
            const POINT cur{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            castlemist::render::orbit(static_cast<float>(g_drag.last.x - cur.x) * 0.01f,
                                      static_cast<float>(g_drag.last.y - cur.y) * 0.01f);
            g_drag.last = cur;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_drag.on) {
            g_drag.on = false;
            ReleaseCapture();
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        castlemist::render::reset_view();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

bool ModelHost::attach(HWND parent) {
    if (hwnd_) return true;
    if (!parent) return false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = host_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
    wc.lpszClassName = kHostClass;
    RegisterClassExW(&wc);

    // Slint (winit) paints the whole client area; with WS_CLIPCHILDREN its
    // OpenGL frames leave the child's pixels alone.
    SetWindowLongPtrW(parent, GWL_STYLE, GetWindowLongPtrW(parent, GWL_STYLE) | WS_CLIPCHILDREN);

    hwnd_ = CreateWindowExW(0, kHostClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 64, 64, parent, nullptr, inst,
                            nullptr);
    if (!hwnd_) return false;
    if (!castlemist::render::initialize(hwnd_)) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }
    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
    castlemist::render::set_gizmo_mode(castlemist::render::GizmoMode::None);  // a viewer here, not an editor
    return true;
}

void ModelHost::place(const RECT& r) {
    if (!hwnd_) return;
    const bool moved = r.left != at_.left || r.top != at_.top || r.right != at_.right || r.bottom != at_.bottom;
    if (!moved && shown_) return;
    at_ = r;
    const int w = std::max<int>(1, r.right - r.left), h = std::max<int>(1, r.bottom - r.top);
    SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    shown_ = true;
    castlemist::render::on_resize(w, h);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ModelHost::hide() {
    if (!hwnd_ || !shown_) return;
    ShowWindow(hwnd_, SW_HIDE);
    shown_ = false;
}

void ModelHost::set_model(const ModelPreview& model) {
    if (!hwnd_) return;
    castlemist::render::set_model(model);
    castlemist::render::clear_environment_rig();
    castlemist::render::set_mode(castlemist::render::RenderMode::Full);
    has_model_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void ModelHost::clear() {
    if (!hwnd_) return;
    castlemist::render::clear_model();
    has_model_ = false;
}

bool InfoText::create(HINSTANCE instance) {
    // A never-shown popup owns the Edit control the info code writes into.
    owner_ = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance,
                             nullptr);
    if (!owner_) return false;
    edit_ = castlemist::info::create(owner_, instance, 1);
    return edit_ != nullptr;
}

std::vector<InfoLine> InfoText::lines(const Gw2Dat& dat, uint32_t mft_index, const ExtractedEntry& entry,
                                      const std::wstring& extra) {
    std::vector<InfoLine> out;
    if (!edit_) return out;
    castlemist::info::show_entry_info(edit_, dat, mft_index, entry, extra);
    const int len = GetWindowTextLengthW(edit_);
    std::wstring text(static_cast<size_t>(len) + 1, L'\0');
    GetWindowTextW(edit_, text.data(), len + 1);
    text.resize(static_cast<size_t>(len));

    size_t at = 0;
    while (at <= text.size()) {
        size_t end = text.find(L"\r\n", at);
        if (end == std::wstring::npos) end = text.size();
        std::wstring line = text.substr(at, end - at);
        at = end + 2;
        while (!line.empty() && (line.back() == L' ' || line.back() == L'\r')) line.pop_back();
        if (line.empty()) continue;
        auto header_of = [&](const wchar_t* mark) -> bool {
            const size_t m = wcslen(mark);
            if (line.size() > 2 * m && line.compare(0, m, mark) == 0 && line.compare(line.size() - m, m, mark) == 0) {
                std::wstring h = line.substr(m, line.size() - 2 * m);
                while (!h.empty() && h.front() == L' ') h.erase(h.begin());
                while (!h.empty() && h.back() == L' ') h.pop_back();
                for (auto& ch : h) ch = static_cast<wchar_t>(towupper(ch));
                out.push_back({to_utf8(h), {}, true});
                return true;
            }
            return false;
        };
        if (header_of(L"===") || header_of(L"---")) continue;
        const size_t colon = line.find(L": ");
        if (colon != std::wstring::npos && colon > 0 && colon < 40) {
            out.push_back({to_utf8(line.substr(0, colon)), to_utf8(line.substr(colon + 2)), false});
        } else {
            out.push_back({{}, to_utf8(line), false});
        }
    }
    return out;
}

void style_frame(HWND top) {
    using SetAttr = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    auto set = reinterpret_cast<SetAttr>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    if (!set) return;
    constexpr DWORD kDarkMode = 20, kCaptionColor = 35, kTextColor = 36;  // DWMWA_* (Windows 10 2004 / 11)
    const BOOL dark = TRUE;
    const COLORREF caption = RGB(0x1c, 0x1f, 0x26), text = RGB(0xe6, 0xe8, 0xee);
    set(top, kDarkMode, &dark, sizeof dark);
    set(top, kCaptionColor, &caption, sizeof caption);
    set(top, kTextColor, &text, sizeof text);
}

bool save_window_png(HWND top, const std::string& path) {
    RECT r{};
    if (!GetWindowRect(top, &r)) return false;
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
    constexpr UINT kRenderFullContent = 0x00000002;  // PW_RENDERFULLCONTENT
    BOOL ok = PrintWindow(top, mem, kRenderFullContent);
    if (!ok) ok = BitBlt(mem, 0, 0, w, h, screen, r.left, r.top, SRCCOPY);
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
        written = stbi_write_png(path.c_str(), w, h, 4, rgba.data(), w * 4) != 0;
    }
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return written;
}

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

} // namespace cmproto
