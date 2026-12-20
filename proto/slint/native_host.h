/// @file
/// @brief The Win32 side of the prototype: the native D3D11 model surface that
///        sits in the Slint window as a child HWND, Castlemist's info panel
///        text read back as key/value rows, and the window screenshot used by
///        the automated tour.

#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/native/gw2dat.h"

namespace cmproto {

/// Castlemist's own D3D11 model viewer (castlemist::render), unchanged, bound to
/// a child window of the Slint window. Slint keeps drawing the whole client area
/// with OpenGL; the parent gets WS_CLIPCHILDREN so its frames leave the child's
/// rectangle alone, and the child presents its own swap chain there.
class ModelHost {
public:
    /// Creates the child (hidden) and the renderer's device. False when D3D11 fails.
    bool attach(HWND parent);
    /// Moves the child over @p r (parent client pixels) and shows it; resizes the
    /// swap chain and redraws only when the size changed.
    void place(const RECT& r);
    void hide();
    void set_model(const ModelPreview& model);
    void clear();
    bool attached() const { return hwnd_ != nullptr; }
    bool has_model() const { return has_model_; }
    HWND hwnd() const { return hwnd_; }

private:
    HWND hwnd_ = nullptr;
    RECT at_{};
    bool shown_ = false;
    bool has_model_ = false;
};

/// One line of the details list.
struct InfoLine {
    std::string key, value;
    bool header = false;
};

/// castlemist::info::show_entry_info writes into an Edit control; this keeps a
/// hidden one and turns its text back into rows ("--- Index ---" -> header,
/// "Key: value" -> row), so the prototype shows exactly the main app's details.
class InfoText {
public:
    bool create(HINSTANCE instance);
    std::vector<InfoLine> lines(const Gw2Dat& dat, uint32_t mft_index, const ExtractedEntry& entry,
                                const std::wstring& extra);

private:
    HWND owner_ = nullptr;
    HWND edit_ = nullptr;
};

/// Asks DWM for a dark title bar in the panel colour (#1c1f26) instead of the
/// system accent. Resolved with GetProcAddress, as the main app does: no dwmapi link.
void style_frame(HWND top);

/// Captures @p top (window frame included) with PrintWindow(PW_RENDERFULLCONTENT),
/// which also picks up the D3D child, and writes a PNG. False on failure.
bool save_window_png(HWND top, const std::string& path);

std::string to_utf8(const std::wstring& w);
std::wstring to_wide(const std::string& s);

} // namespace cmproto
