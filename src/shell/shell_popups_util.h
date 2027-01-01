/// @file
/// @brief What the three files of the shell's popups share (shell_popups.cpp,
///        shell_popups_gallery.cpp, shell_popups_materials.cpp): text and colour
///        conversion, a window's palette, a model that changes only where it must,
///        and pixels as a Slint image.

#pragma once

#include "shell_popups.h"

#include "shell_app.h"
#include "shell_win32.h"
#include "shown_text.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace castlemist::shell::popup_util {

inline slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }

/// A control's text as Slint shows it: UTF-8, with an edit control's CR LF as LF.
inline slint::SharedString text_of(const std::wstring& w) {
    std::string s = to_utf8(w);
    s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
    return ss(s);
}

inline std::wstring wide_of(const slint::SharedString& s) { return to_wide(std::string(s.data(), s.size())); }

/// 0xRRGGBB.
inline slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

/// Each window has its own Theme global: the shell's palette, as App::apply_palette sets it.
template <typename Handle>
void apply_theme(const Handle& h) {
    const cm::Palette p = cm::palette();
    const auto& t = h->template global<Theme>();
    t.set_dark(p.dark);
    t.set_bg(rgb(p.bg));
    t.set_panel(rgb(p.panel));
    t.set_raised(rgb(p.card));
    t.set_hairline(rgb(p.border));
    t.set_text(rgb(p.text));
    t.set_muted(rgb(p.subtle));
    t.set_accent(rgb(p.accent));
    t.set_icons(ss(icon_font_family()));
}

/// Changes only the rows that differ, so an element under the pointer keeps its state.
template <typename T>
void sync(slint::VectorModel<T>& model, const std::vector<T>& rows) {
    while (model.row_count() > rows.size()) model.erase(model.row_count() - 1);
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i >= model.row_count()) model.push_back(rows[i]);
        else if (!(*model.row_data(i) == rows[i])) model.set_row_data(i, rows[i]);
    }
}

/// RGBA8 or BGRA8 pixels, rows top-down, as an image Slint draws.
inline slint::Image image_of(const uint8_t* px, int width, int height, bool bgra) {
    if (!px || width <= 0 || height <= 0) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    slint::Rgba8Pixel* out = buf.begin();
    const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (!bgra) {
        std::memcpy(out, px, n * 4);
    } else {
        for (size_t i = 0; i < n; ++i) {
            out[i].r = px[i * 4 + 2];
            out[i].g = px[i * 4 + 1];
            out[i].b = px[i * 4];
            out[i].a = px[i * 4 + 3];
        }
    }
    return slint::Image(buf);
}

} // namespace castlemist::shell::popup_util
