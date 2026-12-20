/// @file
/// @brief cm_slint_d3d_repro: does a Slint renderer draw beside a native D3D11 child?
///
/// One Slint window (repro.slint) and, optionally, one native child HWND over its
/// "slot", either a plain GDI window or a D3D11 swap chain presenting a solid
/// colour every 16 ms. Each suspect is one switch:
///
///   --renderer <name>   SLINT_BACKEND (winit-femtovg, winit-software, winit-femtovg-wgpu, ...)
///   --child none|gdi|d3d
///   --swap flip|blt     the D3D11 swap chain's model (flip: FLIP_DISCARD, blt: DISCARD)
///   --clip 0|1          WS_CLIPCHILDREN on the Slint window (default 1)
///   --move-in-render    move the child from the BeforeRendering notifier (as the shell does)
///   --early             create the child before the first frame (else after 1 s)
///   --opaque            turn off the DWM blur-behind winit sets up for a transparent
///                       window (Slint creates its window transparent)
///   --seconds N         how long to animate (default 3)
///   --log <file>        append one result line
///
/// The verdict comes from the screen, not from the renderer's own say-so: after the
/// run the window is made topmost and the pixels of a Slint-only spot and of the
/// child are read back with BitBlt from the screen. "drew" means the Slint spot has
/// the window's background colour (#3060c0); the moving bar proves it kept drawing.

#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi1_2.h>
#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "repro.h"

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
    std::string renderer, child = "d3d", swap = "flip", log;
    bool clip = true, move_in_render = false, early = false, opaque = false;
    double seconds = 3;
};

struct D3DChild {
    HWND hwnd = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain1* swap = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    int presents = 0;

    bool create(HWND parent, bool flip) {
        hwnd = CreateWindowExW(0, L"cm_repro_child", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 400, 400, parent,
                               nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!hwnd) return false;
        D3D_FEATURE_LEVEL fl;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                                     D3D11_SDK_VERSION, &dev, &fl, &ctx)))
            return false;
        IDXGIDevice* dxgi_dev = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory2* factory = nullptr;
        dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi_dev));
        dxgi_dev->GetAdapter(&adapter);
        adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory));
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = 400;
        d.Height = 400;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = flip ? 2 : 1;
        d.SwapEffect = flip ? DXGI_SWAP_EFFECT_FLIP_DISCARD : DXGI_SWAP_EFFECT_DISCARD;
        const HRESULT hr = factory->CreateSwapChainForHwnd(dev, hwnd, &d, nullptr, nullptr, &swap);
        factory->Release();
        adapter->Release();
        dxgi_dev->Release();
        if (FAILED(hr)) return false;
        ID3D11Texture2D* back = nullptr;
        swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back));
        dev->CreateRenderTargetView(back, nullptr, &rtv);
        back->Release();
        return true;
    }
    void present() {
        if (!swap) return;
        const float green[4] = {0.125f, 0.627f, 0.251f, 1.0f};  // #20a040
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->ClearRenderTargetView(rtv, green);
        swap->Present(0, 0);
        ++presents;
    }
};

LRESULT CALLBACK child_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH b = CreateSolidBrush(RGB(0xc0, 0x20, 0xc0));  // GDI child: magenta
        FillRect(dc, &ps.rcPaint, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

COLORREF screen_pixel(int x, int y) {
    HDC s = GetDC(nullptr);
    const COLORREF c = GetPixel(s, x, y);
    ReleaseDC(nullptr, s);
    return c;
}

std::string hex(COLORREF c) {
    char b[16];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", GetRValue(c), GetGValue(c), GetBValue(c));
    return b;
}

bool close_to(COLORREF c, int r, int g, int b) {
    return std::abs(GetRValue(c) - r) < 12 && std::abs(GetGValue(c) - g) < 12 && std::abs(GetBValue(c) - b) < 12;
}

} // namespace

int main(int argc, char** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (a == "--renderer") o.renderer = next();
        else if (a == "--child") o.child = next();
        else if (a == "--swap") o.swap = next();
        else if (a == "--clip") o.clip = next() != "0";
        else if (a == "--move-in-render") o.move_in_render = true;
        else if (a == "--early") o.early = true;
        else if (a == "--opaque") o.opaque = true;
        else if (a == "--seconds") o.seconds = std::atof(next().c_str());
        else if (a == "--log") o.log = next();
    }
    if (!o.renderer.empty()) SetEnvironmentVariableA("SLINT_BACKEND", o.renderer.c_str());

    WNDCLASSW wc{};
    wc.lpfnWndProc = child_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"cm_repro_child";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);

    auto ui = Repro::create();
    const std::string desc = "renderer=" + (o.renderer.empty() ? std::string("default") : o.renderer) + " child=" + o.child +
                             (o.child == "d3d" ? " swap=" + o.swap : std::string()) + " clip=" + (o.clip ? "1" : "0") +
                             (o.move_in_render ? " move-in-render" : "") + (o.early ? " early" : "") +
                             (o.opaque ? " opaque" : "");
    ui->set_caption(slint::SharedString(desc));

    HWND top = nullptr;
    HWND gdi_child = nullptr;
    D3DChild d3d;
    bool child_made = false;
    int frames = 0, notifier_calls = 0;
    std::vector<double> frame_ms;
    Clock::time_point begin_frame, started = Clock::now();
    std::string child_error;

    auto place_child = [&] {
        const HWND c = d3d.hwnd ? d3d.hwnd : gdi_child;
        if (!c) return;
        const float s = ui->window().scale_factor();
        SetWindowPos(c, nullptr, std::lround(ui->get_slot_x() * s), std::lround(ui->get_slot_y() * s),
                     std::lround(ui->get_slot_w() * s), std::lround(ui->get_slot_h() * s), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    auto make_child = [&] {
        if (child_made || !top) return;
        child_made = true;
        if (o.clip) SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
        if (o.opaque) {
            DWM_BLURBEHIND off{};
            off.dwFlags = DWM_BB_ENABLE;
            off.fEnable = FALSE;
            DwmEnableBlurBehindWindow(top, &off);
        }
        if (o.child == "gdi") {
            gdi_child = CreateWindowExW(0, L"cm_repro_child", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 400, 400, top,
                                        nullptr, GetModuleHandleW(nullptr), nullptr);
        } else if (o.child == "d3d") {
            if (!d3d.create(top, o.swap == "flip")) child_error = " child-failed";
        }
        place_child();
    };

    const auto notifier = ui->window().set_rendering_notifier([&](slint::RenderingState st, slint::GraphicsAPI) {
        ++notifier_calls;
        if (st == slint::RenderingState::BeforeRendering) {
            begin_frame = Clock::now();
            if (o.move_in_render) place_child();
        } else if (st == slint::RenderingState::AfterRendering) {
            ++frames;
            frame_ms.push_back(std::chrono::duration<double, std::milli>(Clock::now() - begin_frame).count());
        }
    });

    slint::Timer tick;
    tick.start(slint::TimerMode::Repeated, std::chrono::milliseconds(16), [&] {
        if (!top) {
            top = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (top && o.early) make_child();
        }
        const double t = std::chrono::duration<double>(Clock::now() - started).count();
        if (top && !child_made && t > 1.0) make_child();
        ui->set_phase(static_cast<float>(std::fmod(t, 1.0)));
        d3d.present();
        if (top && t > o.seconds) {
            tick.stop();
            // The verdict, from the screen: topmost first, so no other window covers it.
            SetWindowPos(top, HWND_TOPMOST, 40, 40, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
            SetForegroundWindow(top);
            static slint::Timer probe;
            probe.start(slint::TimerMode::SingleShot, std::chrono::milliseconds(500), [&] {
                const float s = ui->window().scale_factor();
                POINT slint_spot{static_cast<LONG>(10 * s), static_cast<LONG>(300 * s)};
                POINT child_spot{static_cast<LONG>((ui->get_slot_x() + 200) * s), static_cast<LONG>((ui->get_slot_y() + 200) * s)};
                ClientToScreen(top, &slint_spot);
                ClientToScreen(top, &child_spot);
                const COLORREF sp = screen_pixel(slint_spot.x, slint_spot.y);
                const COLORREF cp = screen_pixel(child_spot.x, child_spot.y);
                double mean = 0;
                for (double m : frame_ms) mean += m;
                if (!frame_ms.empty()) mean /= frame_ms.size();
                const bool drew = close_to(sp, 0x30, 0x60, 0xc0);
                char line[512];
                std::snprintf(line, sizeof line,
                              "%s%s | notifier=%s frames=%d mean_frame_ms=%.2f presents=%d | slint_pixel=%s child_pixel=%s | %s\n",
                              desc.c_str(), child_error.c_str(), notifier ? "unavailable" : "yes", frames, mean, d3d.presents,
                              hex(sp).c_str(), hex(cp).c_str(), drew ? "SLINT DREW" : "SLINT DID NOT DRAW");
                std::fputs(line, stdout);
                if (!o.log.empty()) std::ofstream(o.log, std::ios::app) << line;
                SetWindowPos(top, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                slint::quit_event_loop();
            });
        }
    });

    ui->show();
    slint::run_event_loop();
    return 0;
}
