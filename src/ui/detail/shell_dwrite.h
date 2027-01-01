/// @file
/// @brief DirectWrite's factory and glyph drawing for the shell's font code (shell_web_font.cpp,
///        shell_font_draw.cpp, book_pages.cpp). Private to the ui layer.

#pragma once

#include <cstdint>
#include <functional>

struct IDWriteFactory5;
struct DWRITE_GLYPH_RUN;

namespace castlemist::ui::shell::detail {

/// DirectWrite's isolated factory, made once; null on a Windows before 10 1703.
/// dwrite.dll is loaded on first use, so the program does not import it.
IDWriteFactory5* dwrite_factory5();

/// Hands every pixel of @p run that has ink to @p put, with how much: grey, not in colours.
/// The run starts at (@p x, @p baseline); @p scale: pixels for one unit.
bool draw_glyph_run(const DWRITE_GLYPH_RUN& run, float scale, float x, float baseline, const std::function<void(int x, int y, uint8_t v)>& put);

} // namespace castlemist::ui::shell::detail
