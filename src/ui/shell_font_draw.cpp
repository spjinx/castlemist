/// @file
/// @brief An outline font opened from memory and drawn (castlemist/ui/shell_font.h):
///        DirectWrite's in-memory font loader, glyph runs rendered to coverage, the
///        EOT unpacker, and the character grid with its own digits.
///
/// Nothing here installs a font. DirectWrite reads the bytes through
/// IDWriteInMemoryFontFileLoader, in a factory of its own (ISOLATED: no system font
/// cache is shared). Glyphs are looked up in the font's cmap and drawn by index, so
/// there is no layout and no font fallback: a character the font lacks has glyph 0 and
/// is drawn here as an empty box.
///
/// The one exception is a MicroType-packed EOT, which only Windows' t2embed unpacks:
/// TTLoadEmbeddedFont loads it privately to this process (TTLOAD_PRIVATE: no other
/// program sees it), GDI hands back the unpacked font's bytes, and it is unloaded
/// again before font_open() returns. Drawing then goes the DirectWrite way as above.

#include "castlemist/ui/shell_font.h"

#include "castlemist/ui/shell_web.h"
#include "detail/shell_dwrite.h"

#include <windows.h>

#include <dwrite_3.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace castlemist::ui::shell {

/// The font's bytes and DirectWrite's face over them.
struct OutlineFont {
    IDWriteFactory5* factory = nullptr;
    IDWriteInMemoryFontFileLoader* loader = nullptr;
    IDWriteFontFile* file = nullptr;
    IDWriteFontFace* face = nullptr;
    DWRITE_FONT_METRICS metrics{};
    OutlineFont() = default;
    OutlineFont(const OutlineFont&) = delete;
    OutlineFont& operator=(const OutlineFont&) = delete;
    ~OutlineFont() {
        if (face) face->Release();
        if (file) file->Release();
        if (loader) {
            if (factory) factory->UnregisterFontFileLoader(loader);
            loader->Release();   // the loader held the only copy of the font's bytes
        }
    }
};

namespace {

constexpr size_t kMaxFont = size_t(32) << 20;

std::wstring widen(const std::string& s) {
    const int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(need > 0 ? need : 0), L'\0');
    if (need > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), need);
    return w;
}

// ---------------------------------------------------------------- EOT --

struct EotStream {
    const uint8_t* d = nullptr;
    size_t n = 0, at = 0;
};

unsigned long __cdecl eot_read(void* stream, void* buffer, const unsigned long count) {
    auto* s = static_cast<EotStream*>(stream);
    const size_t k = std::min<size_t>(count, s->n - s->at);
    std::memcpy(buffer, s->d + s->at, k);
    s->at += k;
    return static_cast<unsigned long>(k);
}

/// A MicroType-packed EOT to its sfnt, through t2embed and GDI.
bool unpack_eot_t2embed(const uint8_t* d, size_t n, const fontfmt::EotInfo& eot, std::vector<uint8_t>& sfnt, std::string& why) {
    static std::mutex one;   // the loaded font is process-wide while it lasts
    std::lock_guard<std::mutex> lock(one);
    HMODULE m = LoadLibraryExW(L"t2embed.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using ReadProc = unsigned long(__cdecl*)(void*, void*, const unsigned long);
    using Load = LONG(WINAPI*)(HANDLE*, ULONG, ULONG*, ULONG, ULONG*, ReadProc, void*, LPWSTR, LPSTR, void*);
    using Delete = LONG(WINAPI*)(HANDLE, ULONG, ULONG*);
    auto load = m ? reinterpret_cast<Load>(reinterpret_cast<void*>(GetProcAddress(m, "TTLoadEmbeddedFont"))) : nullptr;
    auto unload = m ? reinterpret_cast<Delete>(reinterpret_cast<void*>(GetProcAddress(m, "TTDeleteEmbeddedFont"))) : nullptr;
    if (!load || !unload) {
        why = "This EOT font is MicroType packed, and this Windows has no t2embed to unpack it.";
        return false;
    }
    if (eot.family.empty()) {
        why = "This EOT font is MicroType packed and names no family, so Windows cannot hand it back unpacked.";
        return false;
    }
    EotStream stream{d, n, 0};
    HANDLE font = nullptr;
    ULONG privileges = 0, status = 0;
    constexpr ULONG kLoadPrivate = 1, kPreviewPrint = 4;
    const LONG err = load(&font, kLoadPrivate, &privileges, kPreviewPrint, &status, eot_read, &stream, nullptr, nullptr, nullptr);
    if (err != 0 || !font) {
        why = "Windows did not unpack this EOT font (t2embed error " + std::to_string(err) + ").";
        return false;
    }
    bool ok = false;
    HDC dc = CreateCompatibleDC(nullptr);
    const std::wstring family = widen(eot.family);
    HFONT gdi = dc ? CreateFontW(-32, 0, 0, 0, FW_DONTCARE, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS,
                                 CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, family.c_str())
                   : nullptr;
    if (gdi) {
        HGDIOBJ old = SelectObject(dc, gdi);
        // GDI must have picked the font just loaded, not a stand-in.
        wchar_t face[LF_FACESIZE + 1] = {};
        GetTextFaceW(dc, LF_FACESIZE, face);
        if (_wcsicmp(face, family.substr(0, LF_FACESIZE - 1).c_str()) == 0) {
            const DWORD size = GetFontData(dc, 0, 0, nullptr, 0);
            if (size != GDI_ERROR && size >= 12 && size <= kMaxFont) {
                sfnt.resize(size);
                ok = GetFontData(dc, 0, 0, sfnt.data(), size) == size;
            }
        }
        SelectObject(dc, old);
        DeleteObject(gdi);
    }
    if (dc) DeleteDC(dc);
    unload(font, 0, &status);
    if (!ok) {
        sfnt.clear();
        why = "Windows unpacked this EOT font but did not hand back its data.";
    }
    return ok;
}

bool eot_to_sfnt(const uint8_t* d, size_t n, const fontfmt::EotInfo& eot, std::vector<uint8_t>& sfnt, std::string& why) {
    if (n > kMaxFont) {
        why = "The font is larger than 32 MiB.";
        return false;
    }
    if (eot.compressed) return unpack_eot_t2embed(d, n, eot, sfnt, why);
    sfnt.assign(d + eot.font_offset, d + eot.font_offset + eot.font_size);
    if (eot.scrambled)
        for (uint8_t& b : sfnt) b ^= 0x50;
    return true;
}

// ------------------------------------------------------------- drawing --

/// A coverage canvas: one byte a pixel.
struct Canvas {
    int w = 0, h = 0;
    std::vector<uint8_t> a;
    Canvas(int width, int height) : w(width), h(height), a(static_cast<size_t>(width) * height, 0) {}
    void put(int x, int y, uint8_t v) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        uint8_t& p = a[static_cast<size_t>(y) * w + x];
        p = std::max(p, v);
    }
    void box(int x0, int y0, int x1, int y1, uint8_t v) {   // outline, inclusive corners
        for (int x = x0; x <= x1; ++x) {
            put(x, y0, v);
            put(x, y1, v);
        }
        for (int y = y0; y <= y1; ++y) {
            put(x0, y, v);
            put(x1, y, v);
        }
    }
    void fill(int x0, int y0, int x1, int y1, uint8_t v) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) put(x, y, v);
    }
    /// White with the coverage as alpha.
    void to_pixels(ImagePixels& out, const char* format) const {
        auto rgba = std::make_shared<std::vector<uint8_t>>(a.size() * 4, 255);
        for (size_t i = 0; i < a.size(); ++i) (*rgba)[i * 4 + 3] = a[i];
        out.width = w;
        out.height = h;
        out.rgba = std::move(rgba);
        out.format = format;
    }
};

/// Draws @p count glyphs of @p font, by index, from (@p x, @p baseline).
bool draw_run(const OutlineFont& font, const UINT16* indices, const FLOAT* advances, UINT32 count, float px, float x,
              float baseline, Canvas& canvas) {
    if (count == 0) return true;
    DWRITE_GLYPH_RUN run{};
    run.fontFace = font.face;
    run.fontEmSize = px;
    run.glyphCount = count;
    run.glyphIndices = indices;
    run.glyphAdvances = advances;
    return detail::draw_glyph_run(run, 1.0f, x, baseline, [&](int cx, int cy, uint8_t v) { canvas.put(cx, cy, v); });
}

// 5 x 7 digits for the grid's codes: no font of the PC is used for them either.
const uint8_t kDigits[16][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
};

void draw_code(Canvas& c, uint32_t code, int cx, int y, int dot) {
    char text[12];
    const int len = std::snprintf(text, sizeof text, "%04X", code);
    int x = cx - (len * 6 - 1) * dot / 2;
    for (int i = 0; i < len; ++i, x += 6 * dot) {
        const int digit = text[i] <= '9' ? text[i] - '0' : text[i] - 'A' + 10;
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (kDigits[digit][row] & (0x10 >> col))
                    c.fill(x + col * dot, y + row * dot, x + col * dot + dot - 1, y + row * dot + dot - 1, 255);
    }
}

} // namespace

namespace detail {

bool draw_glyph_run(const DWRITE_GLYPH_RUN& run, float scale, float x, float baseline, const std::function<void(int, int, uint8_t)>& put) {
    IDWriteGlyphRunAnalysis* analysis = nullptr;
    // Through the base interface: the later factories' overloads hide this one.
    IDWriteFactory* base = dwrite_factory5();
    if (!base || FAILED(base->CreateGlyphRunAnalysis(&run, scale, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC, DWRITE_MEASURING_MODE_NATURAL,
                                                     x, baseline, &analysis)) ||
        !analysis)
        return false;
    RECT r{};
    bool ok = SUCCEEDED(analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &r));
    const int64_t w = int64_t(r.right) - r.left, h = int64_t(r.bottom) - r.top;
    if (ok && w > 0 && h > 0 && w <= 16384 && h <= 16384) {
        std::vector<uint8_t> tex(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
        ok = SUCCEEDED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &r, tex.data(), static_cast<UINT32>(tex.size())));
        if (ok) {
            // The three sub-pixel samples of a pixel, averaged to one grey.
            for (int y = 0; y < h; ++y) {
                const uint8_t* row = tex.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3;
                for (int xx = 0; xx < w; ++xx) {
                    const unsigned v = (unsigned(row[xx * 3]) + row[xx * 3 + 1] + row[xx * 3 + 2] + 1) / 3;
                    if (v) put(r.left + xx, r.top + y, static_cast<uint8_t>(v));
                }
            }
        }
    }
    analysis->Release();
    return ok;
}

} // namespace detail

FontOpened font_open(const uint8_t* d, size_t n) {
    FontOpened out;
    out.format = fontfmt::font_format_of(d, n);
    if (out.format == fontfmt::FontFormat::None) {
        out.error = "This is not a font Castlemist reads.";
        return out;
    }
    if (n > kMaxFont) {
        out.error = "The font is larger than 32 MiB.";
        return out;
    }
    std::vector<uint8_t> unpacked;
    const uint8_t* sfnt = d;
    size_t size = n;
    std::string why;
    if (out.format == fontfmt::FontFormat::Woff || out.format == fontfmt::FontFormat::Woff2) {
        if (!web_font_sfnt(d, n, unpacked, why)) {
            out.error = "The font did not unpack: " + why + ".";
            return out;
        }
    } else if (out.format == fontfmt::FontFormat::Eot) {
        out.eot = fontfmt::read_eot(d, n);
        if (!out.eot.ok) {
            out.error = out.eot.error;
            return out;
        }
        if (!eot_to_sfnt(d, n, out.eot, unpacked, why)) {
            out.error = why;
            return out;
        }
    }
    if (!unpacked.empty()) {
        sfnt = unpacked.data();
        size = unpacked.size();
    }
    out.info = fontfmt::read_sfnt(sfnt, size);
    if (!out.info.ok) {
        out.error = out.info.error;
        return out;
    }

    IDWriteFactory5* factory = detail::dwrite_factory5();
    if (!factory) {
        out.error = "This Windows has no DirectWrite (1703 or later) to draw the font with.";
        return out;
    }
    auto font = std::make_shared<OutlineFont>();
    font->factory = factory;
    bool ok = SUCCEEDED(factory->CreateInMemoryFontFileLoader(&font->loader)) && font->loader;
    if (ok && FAILED(factory->RegisterFontFileLoader(font->loader))) {
        font->loader->Release();
        font->loader = nullptr;
        ok = false;
    }
    // No owner object: the loader copies the bytes and frees them with itself.
    ok = ok && SUCCEEDED(font->loader->CreateInMemoryFontFileReference(factory, sfnt, static_cast<UINT32>(size), nullptr, &font->file)) &&
         font->file;
    BOOL supported = FALSE;
    DWRITE_FONT_FILE_TYPE file_type = DWRITE_FONT_FILE_TYPE_UNKNOWN;
    DWRITE_FONT_FACE_TYPE face_type = DWRITE_FONT_FACE_TYPE_UNKNOWN;
    UINT32 faces = 0;
    ok = ok && SUCCEEDED(font->file->Analyze(&supported, &file_type, &face_type, &faces)) && supported && faces >= 1;
    ok = ok && SUCCEEDED(factory->CreateFontFace(face_type, 1, &font->file, 0, DWRITE_FONT_SIMULATIONS_NONE, &font->face)) && font->face;
    if (!ok) {
        out.error = "Windows could not read the font's outlines, so it is not drawn.";
        return out;
    }
    font->face->GetMetrics(&font->metrics);
    if (font->metrics.designUnitsPerEm == 0) {
        out.error = "The font says its em is 0 units, so it cannot be drawn.";
        return out;
    }
    out.font = std::move(font);
    return out;
}

namespace {
/// The glyphs' metrics; a glyph whose own do not read gets half an em.
void glyph_metrics(const OutlineFont& font, const std::vector<UINT16>& indices, std::vector<DWRITE_GLYPH_METRICS>& out) {
    if (SUCCEEDED(font.face->GetDesignGlyphMetrics(indices.data(), static_cast<UINT32>(indices.size()), out.data(), FALSE))) return;
    for (size_t i = 0; i < indices.size(); ++i)
        if (FAILED(font.face->GetDesignGlyphMetrics(&indices[i], 1, &out[i], FALSE))) {
            out[i] = {};
            out[i].advanceWidth = font.metrics.designUnitsPerEm / 2u;
        }
}
} // namespace

bool font_draw_line(const OutlineFont& font, const std::u32string& text, float px, int max_width, ImagePixels& out, int* missing) {
    if (missing) *missing = 0;
    px = std::clamp(px, 4.0f, 512.0f);
    max_width = std::clamp(max_width, 16, 8192);
    const float unit = px / static_cast<float>(font.metrics.designUnitsPerEm);
    const int pad = 2;
    const int ascent = static_cast<int>(std::ceil(font.metrics.ascent * unit));
    const int descent = static_cast<int>(std::ceil(font.metrics.descent * unit));
    const int height = std::clamp(ascent + descent + pad * 2, 8, 2048);

    const size_t count = std::min<size_t>(text.size(), 512);
    std::vector<UINT32> codes(text.begin(), text.begin() + static_cast<ptrdiff_t>(count));
    std::vector<UINT16> indices(count, 0);
    std::vector<DWRITE_GLYPH_METRICS> metrics(count);
    std::vector<FLOAT> advances(count, 0.0f);
    if (count) {
        if (FAILED(font.face->GetGlyphIndices(codes.data(), static_cast<UINT32>(count), indices.data()))) return false;
        glyph_metrics(font, indices, metrics);
    }
    float width = 0;
    const float box = px * 0.6f;
    for (size_t i = 0; i < count; ++i) {
        advances[i] = indices[i] == 0 ? box : static_cast<float>(metrics[i].advanceWidth) * unit;
        width += advances[i];
    }
    Canvas canvas(std::clamp(static_cast<int>(std::ceil(width)) + pad * 2, 16, max_width), height);
    const float baseline = static_cast<float>(pad + ascent);
    // The glyphs the font has, in runs; an empty box where it has none.
    float x = static_cast<float>(pad);
    for (size_t i = 0; i < count;) {
        if (x > static_cast<float>(canvas.w)) break;
        if (indices[i] == 0) {
            if (missing) ++*missing;
            const int x0 = static_cast<int>(x + box * 0.12f), x1 = static_cast<int>(x + box * 0.88f);
            canvas.box(x0, static_cast<int>(baseline - px * 0.68f), x1, static_cast<int>(baseline), 200);
            x += advances[i++];
            continue;
        }
        size_t end = i;
        float run_width = 0;
        // Only as far as the picture goes: a longer run is a texture too big to draw.
        while (end < count && indices[end] != 0 && x + run_width <= static_cast<float>(canvas.w)) run_width += advances[end++];
        if (!draw_run(font, indices.data() + i, advances.data() + i, static_cast<UINT32>(end - i), px, x, baseline, canvas)) {
            // One damaged glyph fails its whole run: the others are drawn one by one.
            float at = x;
            for (size_t k = i; k < end; at += advances[k++])
                if (!draw_run(font, &indices[k], &advances[k], 1, px, at, baseline, canvas))
                    canvas.box(static_cast<int>(at), static_cast<int>(baseline - px * 0.68f),
                               static_cast<int>(at + std::max(advances[k], 3.0f)), static_cast<int>(baseline), 200);
        }
        x += run_width;
        i = end;
    }
    canvas.to_pixels(out, "text");
    return true;
}

bool font_draw_grid(const OutlineFont& font, const uint32_t* chars, size_t count, const FontGrid& grid, float scale,
                    ImagePixels& glyphs, ImagePixels& frame) {
    if (!chars || count == 0 || grid.cols <= 0 || grid.rows <= 0 || grid.cell < 16 || grid.width > 16384 || grid.height > 16384) return false;
    count = std::min<size_t>({count, kFontGridPage, static_cast<size_t>(grid.cols) * static_cast<size_t>(grid.rows)});
    scale = std::clamp(scale, 1.0f, 4.0f);
    Canvas g(grid.width, grid.height), f(grid.width, grid.height);
    const int dot = scale >= 1.75f ? 2 : 1;
    const float px = 24.0f * scale;
    const float unit = px / static_cast<float>(font.metrics.designUnitsPerEm);
    // The glyph sits on a baseline in the upper part; the code is under it.
    const float span = static_cast<float>(font.metrics.ascent + font.metrics.descent) * unit;
    const float room = static_cast<float>(grid.cell - 7 * dot) - 8.0f * scale;
    const float top = std::max(2.0f * scale, (room - span) / 2.0f);
    std::vector<UINT32> codes(chars, chars + count);
    std::vector<UINT16> indices(count, 0);
    std::vector<DWRITE_GLYPH_METRICS> metrics(count);
    if (FAILED(font.face->GetGlyphIndices(codes.data(), static_cast<UINT32>(count), indices.data()))) return false;
    glyph_metrics(font, indices, metrics);
    for (size_t i = 0; i < count; ++i) {
        const int cx = static_cast<int>(i % static_cast<size_t>(grid.cols)) * grid.cell;
        const int cy = static_cast<int>(i / static_cast<size_t>(grid.cols)) * grid.cell;
        f.box(cx, cy, cx + grid.cell, cy + grid.cell, 110);
        draw_code(f, chars[i], cx + grid.cell / 2, cy + grid.cell - 7 * dot - static_cast<int>(4 * scale), dot);
        const float baseline = static_cast<float>(cy) + top + static_cast<float>(font.metrics.ascent) * unit;
        const auto empty_box = [&] {
            const int half = static_cast<int>(px * 0.25f);
            g.box(cx + grid.cell / 2 - half, static_cast<int>(baseline - px * 0.68f), cx + grid.cell / 2 + half, static_cast<int>(baseline), 200);
        };
        if (indices[i] == 0) {
            empty_box();
            continue;
        }
        // Centred on its ink, so marks with no advance still sit in the cell.
        const float advance = static_cast<float>(metrics[i].advanceWidth) * unit;
        const float ink = (static_cast<float>(metrics[i].advanceWidth) - static_cast<float>(metrics[i].leftSideBearing) -
                           static_cast<float>(metrics[i].rightSideBearing)) * unit;
        const float left = static_cast<float>(metrics[i].leftSideBearing) * unit;
        const float x = static_cast<float>(cx) + (static_cast<float>(grid.cell) - ink) / 2.0f - left;
        const FLOAT adv = advance;
        // Kept inside its own cell: a glyph wider than the cell is cut, not spilled.
        Canvas cell(grid.cell - 1, grid.cell - 1);
        if (!draw_run(font, &indices[i], &adv, 1, px, x - static_cast<float>(cx + 1), baseline - static_cast<float>(cy + 1), cell)) {
            empty_box();   // this glyph is damaged; the others are not
            continue;
        }
        for (int y = 0; y < cell.h; ++y)
            for (int xx = 0; xx < cell.w; ++xx)
                if (const uint8_t v = cell.a[static_cast<size_t>(y) * cell.w + xx]) g.put(cx + 1 + xx, cy + 1 + y, v);
    }
    g.to_pixels(glyphs, "characters");
    f.to_pixels(frame, "grid");
    return true;
}

} // namespace castlemist::ui::shell
