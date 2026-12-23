/// @file
/// @brief A font as a sample sheet (castlemist/ui/shell_web.h font_sample_sheet):
///        WOFF and WOFF2 unpacked by DirectWrite, the font installed privately for the
///        drawing, the lines drawn with GDI into a top-down DIB.

#include "castlemist/ui/shell_web.h"

#include "detail/shell_dwrite.h"

#include <windows.h>

#include <dwrite_3.h>

#include <algorithm>
#include <cstring>
#include <mutex>

namespace castlemist::ui::shell {

namespace detail {

/// DirectWrite's factory, made once (dwrite.dll is loaded on first use, so the program
/// does not import it).
IDWriteFactory5* dwrite_factory5() {
    static IDWriteFactory5* factory = nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE m = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return;
        using Create = HRESULT(WINAPI*)(DWRITE_FACTORY_TYPE, REFIID, IUnknown**);
        auto create = reinterpret_cast<Create>(reinterpret_cast<void*>(GetProcAddress(m, "DWriteCreateFactory")));
        if (!create) return;
        IUnknown* unknown = nullptr;
        if (FAILED(create(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory), &unknown)) || !unknown) return;
        IDWriteFactory5* f5 = nullptr;
        if (SUCCEEDED(unknown->QueryInterface(__uuidof(IDWriteFactory5), reinterpret_cast<void**>(&f5)))) factory = f5;
        unknown->Release();
    });
    return factory;
}

} // namespace detail

namespace {

IDWriteFactory5* dwrite() { return detail::dwrite_factory5(); }

uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

constexpr size_t kMaxFont = size_t(32) << 20;

/// A WOFF2 UIntBase128, with overflow and non-minimal values rejected.
bool base128(const uint8_t* d, size_t n, size_t& at, uint32_t& value) {
    value = 0;
    if (at == n || d[at] == 0x80) return false;
    for (int i = 0; i < 5 && at < n; ++i) {
        if (value > (UINT32_MAX >> 7)) return false;
        const uint8_t b = d[at++];
        value = (value << 7) | (b & 0x7F);
        if (!(b & 0x80)) return true;
    }
    return false;
}

bool bounded_woff(const uint8_t* d, size_t n) {
    const bool v2 = d[3] == '2';
    const size_t header = v2 ? 48 : 44;
    if (n < header || be32(d + 8) != n) return false;
    const uint16_t count = be16(d + 12);
    const uint32_t declared = be32(d + 16);
    uint64_t sfnt = 12 + size_t(count) * 16;
    if (count == 0 || declared < sfnt || declared > kMaxFont) return false;
    if (be32(d + (v2 ? 36 : 32)) > kMaxFont) return false;  // original metadata length
    if (!v2) {
        if (header + size_t(count) * 20 > n) return false;
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* rec = d + header + i * 20;
            const uint64_t offset = be32(rec + 4), packed = be32(rec + 8), size = be32(rec + 12);
            if (packed > size || offset + packed > n) return false;
            sfnt += (size + 3) & ~uint64_t(3);
            if (sfnt > kMaxFont) return false;
        }
        return sfnt == declared;
    }

    // The sample sheet expects a single sfnt and cannot read a collection's name table.
    if (std::memcmp(d + 4, "ttcf", 4) == 0) return false;
    size_t at = header;
    uint64_t transformed = 0;
    for (size_t i = 0; i < count; ++i) {
        if (at == n) return false;
        const uint8_t flags = d[at++];
        const uint8_t tag = flags & 63;
        bool glyph_table = tag == 10 || tag == 11;  // glyf or loca
        if (tag == 63) {
            if (n - at < 4) return false;
            glyph_table = std::memcmp(d + at, "glyf", 4) == 0 ||
                          std::memcmp(d + at, "loca", 4) == 0;
            at += 4;
        }
        const bool has_transform = glyph_table ? flags >> 6 != 3 : flags >> 6 != 0;
        uint32_t size = 0;
        if (!base128(d, n, at, size)) return false;
        sfnt += (uint64_t(size) + 3) & ~uint64_t(3);
        if (has_transform && !base128(d, n, at, size)) return false;
        transformed += size;
        if (sfnt > kMaxFont || transformed > kMaxFont) return false;
    }
    // WOFF2's reconstructed glyf and loca sizes can differ from the header estimate.
    return be32(d + 20) <= n - at;
}

/// WOFF/WOFF2 to an sfnt through DirectWrite.
bool unpack_web_font(const uint8_t* d, size_t n, std::vector<uint8_t>& out, std::string& why) {
    if (!bounded_woff(d, n)) {
        why = "invalid WOFF header or table lengths, or the declared font exceeds 32 MiB";
        return false;
    }
    IDWriteFactory5* f = dwrite();
    if (!f) {
        why = "this Windows has no DirectWrite 1703+ to unpack WOFF fonts";
        return false;
    }
    const DWRITE_CONTAINER_TYPE type = f->AnalyzeContainerType(d, static_cast<UINT32>(n));
    if (type == DWRITE_CONTAINER_TYPE_UNKNOWN) {
        why = "DirectWrite does not recognise the font container";
        return false;
    }
    IDWriteFontFileStream* stream = nullptr;
    if (FAILED(f->UnpackFontFile(type, d, static_cast<UINT32>(n), &stream)) || !stream) {
        why = "DirectWrite could not unpack the font";
        return false;
    }
    UINT64 size = 0;
    bool ok = SUCCEEDED(stream->GetFileSize(&size)) && size > 0 && size <= kMaxFont;
    if (ok) {
        const void* frag = nullptr;
        void* ctx = nullptr;
        ok = SUCCEEDED(stream->ReadFileFragment(&frag, 0, size, &ctx)) && frag;
        if (ok) {
            out.assign(static_cast<const uint8_t*>(frag), static_cast<const uint8_t*>(frag) + size);
            stream->ReleaseFileFragment(ctx);
        }
    }
    stream->Release();
    if (!ok) why = "the unpacked font is empty or too large";
    return ok;
}

std::string utf16be_to_utf8(const uint8_t* p, size_t bytes) {
    std::wstring w;
    for (size_t i = 0; i + 1 < bytes; i += 2) w.push_back(static_cast<wchar_t>(be16(p + i)));
    if (w.empty()) return {};
    const int need = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(need > 0 ? need : 0), '\0');
    if (need > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), need, nullptr, nullptr);
    return s;
}

std::wstring widen(const std::string& s) {
    const int need = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(need > 0 ? need : 0), L'\0');
    if (need > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), need);
    return w;
}

} // namespace

std::string sfnt_family(const uint8_t* d, size_t n, std::string* subfamily) {
    if (subfamily) subfamily->clear();
    if (n < 12) return {};
    const uint16_t tables = be16(d + 4);
    if (12 + size_t(tables) * 16 > n) return {};
    for (uint16_t t = 0; t < tables; ++t) {
        const uint8_t* rec = d + 12 + size_t(t) * 16;
        if (std::memcmp(rec, "name", 4) != 0) continue;
        const uint64_t off = be32(rec + 8), len = be32(rec + 12);
        if (off + len > n || len < 6) return {};
        const uint8_t* name = d + off;
        const uint16_t count = be16(name + 2);
        const uint16_t strings = be16(name + 4);
        if (6 + size_t(count) * 12 > len || strings > len) return {};
        // Windows US English first, then any Windows language, then any record.
        std::string family, sub, family_win, sub_win, family_any, sub_any;
        for (uint16_t i = 0; i < count; ++i) {
            const uint8_t* r = name + 6 + size_t(i) * 12;
            const uint16_t platform = be16(r), encoding = be16(r + 2), language = be16(r + 4), id = be16(r + 6);
            const uint16_t slen = be16(r + 8), soff = be16(r + 10);
            if (id != 1 && id != 2) continue;
            if (size_t(strings) + soff + slen > len) continue;
            const uint8_t* s = name + strings + soff;
            std::string text;
            if (platform == 3 || platform == 0) text = utf16be_to_utf8(s, slen);
            else if (platform == 1 && encoding == 0) text.assign(reinterpret_cast<const char*>(s), slen);
            else continue;
            const bool windows = platform == 3 && (encoding == 1 || encoding == 10);
            const bool english = windows && language == 0x0409;
            std::string& target = id == 1 ? (english ? family : windows ? family_win : family_any)
                                          : (english ? sub : windows ? sub_win : sub_any);
            if (target.empty()) target = text;
        }
        if (family.empty()) family = family_win.empty() ? family_any : family_win;
        if (sub.empty()) sub = sub_win.empty() ? sub_any : sub_win;
        if (subfamily) *subfamily = sub;
        return family;
    }
    return {};
}

bool web_font_sfnt(const uint8_t* d, size_t n, std::vector<uint8_t>& sfnt, std::string& why) {
    sfnt.clear();
    if (!d || n < 12 || n > kMaxFont || (std::memcmp(d, "wOFF", 4) != 0 && std::memcmp(d, "wOF2", 4) != 0)) {
        why = "not a WOFF font";
        return false;
    }
    return unpack_web_font(d, n, sfnt, why);
}

bool font_sample_sheet(const uint8_t* d, size_t n, int width, ImagePixels& out, std::string& family, std::string& why) {
    family.clear();
    if (!d || n < 12 || n > kMaxFont) {
        why = "not a font this viewer reads";
        return false;
    }
    std::vector<uint8_t> sfnt;
    if (std::memcmp(d, "wOFF", 4) == 0 || std::memcmp(d, "wOF2", 4) == 0) {
        if (!unpack_web_font(d, n, sfnt, why)) return false;
    } else {
        sfnt.assign(d, d + n);
    }
    std::string sub;
    family = sfnt_family(sfnt.data(), sfnt.size(), &sub);
    if (family.empty()) {
        why = "the font has no family name";
        return false;
    }
    DWORD installed = 0;
    HANDLE font = AddFontMemResourceEx(sfnt.data(), static_cast<DWORD>(sfnt.size()), nullptr, &installed);
    if (!font || installed == 0) {
        why = "Windows did not accept the font";
        return false;
    }

    width = std::clamp(width, 320, 2048);
    const std::wstring face = widen(family);
    const bool bold = sub.find("Bold") != std::string::npos;
    const bool italic = sub.find("Italic") != std::string::npos;
    struct Line {
        int px;
        std::wstring text;
        bool label;
    };
    const std::wstring pangram = L"The quick brown fox jumps over the lazy dog";
    std::vector<Line> lines = {
        {30, widen(family + (sub.empty() ? "" : " " + sub)), false},
        {13, L"", true},
        {22, L"ABCDEFGHIJKLMNOPQRSTUVWXYZ", false},
        {22, L"abcdefghijklmnopqrstuvwxyz", false},
        {22, L"0123456789 .,:;!?’\"&@#%(){}[]/\\*+-=<>", false},
        {22, L"ÀÉÎÕÜ àéîõü ßæø €£¥", false},
    };
    for (int px : {12, 16, 20, 28, 36, 48}) lines.push_back({px, std::to_wstring(px) + L" px  " + pangram, false});

    HDC dc = CreateCompatibleDC(nullptr);
    const int pad = 24;
    int height = pad;
    std::vector<int> ys;
    for (const Line& l : lines) {
        ys.push_back(height);
        height += l.label ? 18 : l.px + l.px / 2 + 6;
    }
    height += pad;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;   // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(dc);
        RemoveFontMemResourceEx(font);
        why = "could not make the sheet's bitmap";
        return false;
    }
    HGDIOBJ old_bmp = SelectObject(dc, bmp);
    RECT all{0, 0, width, height};
    HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &all, white);
    DeleteObject(white);
    SetBkMode(dc, TRANSPARENT);
    for (size_t i = 0; i < lines.size(); ++i) {
        const Line& l = lines[i];
        const bool label = l.label;
        HFONT f = CreateFontW(-l.px, 0, 0, 0, bold && !label ? FW_BOLD : FW_NORMAL, italic && !label, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_TT_ONLY_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH,
                              label ? L"Segoe UI" : face.c_str());
        HGDIOBJ old_font = SelectObject(dc, f);
        SetTextColor(dc, label ? RGB(110, 110, 110) : RGB(20, 20, 20));
        std::wstring text = l.text;
        if (label) text = L"Sample sheet drawn by Windows from the font's own outlines";
        RECT r{pad, ys[i], width - pad, ys[i] + (label ? 18 : l.px * 2)};
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old_font);
        DeleteObject(f);
    }
    GdiFlush();
    auto rgba = std::make_shared<std::vector<uint8_t>>(size_t(width) * height * 4);
    const uint8_t* src = static_cast<const uint8_t*>(bits);
    for (size_t p = 0; p < size_t(width) * height; ++p) {
        (*rgba)[p * 4 + 0] = src[p * 4 + 2];
        (*rgba)[p * 4 + 1] = src[p * 4 + 1];
        (*rgba)[p * 4 + 2] = src[p * 4 + 0];
        (*rgba)[p * 4 + 3] = 255;
    }
    SelectObject(dc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    RemoveFontMemResourceEx(font);
    out.width = width;
    out.height = height;
    out.rgba = std::move(rgba);
    out.format = std::memcmp(d, "wOF2", 4) == 0 ? "WOFF2 font" : std::memcmp(d, "wOFF", 4) == 0 ? "WOFF font" : "font";
    return true;
}

} // namespace castlemist::ui::shell
