/// @file
/// @brief DirectWrite's factory for the shell's font code (shell_web_font.cpp,
///        shell_font_draw.cpp). Private to the ui layer.

#pragma once

struct IDWriteFactory5;

namespace castlemist::ui::shell::detail {

/// DirectWrite's isolated factory, made once; null on a Windows before 10 1703.
/// dwrite.dll is loaded on first use, so the program does not import it.
IDWriteFactory5* dwrite_factory5();

} // namespace castlemist::ui::shell::detail
