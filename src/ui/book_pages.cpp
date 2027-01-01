/// @file
/// @brief The pages of an in-game book (castlemist/ui/book_pages.h).

#include "castlemist/ui/book_pages.h"

#include "detail/shell_dwrite.h"

#include <windows.h>

#include <dwrite_3.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>

namespace castlemist::ui {
namespace {

using Microsoft::WRL::ComPtr;
using book::Block;
using Kind = Block::Kind;

constexpr float kIndent = 40;             // of a list, a quote
constexpr float kFrameHeight = 140;       // of a picture
constexpr float kRuleHeight = 2;

/// How the game's window sets a block: a browser's own rules, with its lines 20 apart.
struct Look {
    float size = 16, line = 20, margin = 0;
    bool bold = false;
};
Look look_of(const Block& b) {
    static constexpr Look kHeadings[6] = {{32, 27, 21.4f, true}, {24, 20, 19.9f, true},   {18.72f, 20, 18.7f, true},
                                          {16, 20, 21.3f, true}, {13.28f, 20, 22.2f, true}, {10.72f, 20, 25, true}};
    switch (b.kind) {
    case Kind::Heading: return kHeadings[std::clamp(b.level, 1, 6) - 1];
    case Kind::Item:
    case Kind::Quote: return {.margin = 16};
    case Kind::Rule: return {.margin = 8};
    default: return {};
    }
}

/// The room between two blocks: the larger of what each wants.
float room(const Block& a, const Block& b) {
    const auto text = [](const Block& x) { return x.kind == Kind::Paragraph || x.kind == Kind::Picture; };
    if (text(a) && text(b)) return 20;
    if (a.kind == Kind::Item && b.kind == Kind::Item) return 0;
    return std::max(look_of(a).margin, look_of(b).margin);
}

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
std::string narrow(const std::wstring& w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

/// A line on its page: of a text, or a rule.
struct Placed {
    size_t text = SIZE_MAX;   ///< in BookPages::Impl::texts; none: a rule
    size_t line = 0;
    float x = 0, y = 0;       ///< on the paper
};
struct Text {
    ComPtr<IDWriteTextLayout> layout, mark;
    std::wstring words;
    std::vector<std::pair<uint32_t, uint32_t>> lines;   ///< first character, how many
    float line_height = 20;
};

/// Ink on a page, through DirectWrite's text renderer: only the line asked for.
class Pen final : public IDWriteTextRenderer {
public:
    ripper::ImageRgba& out;
    float scale;
    float line_height = 20, x = 0, y = 0;   ///< of the line on the paper
    size_t line = 0;

    Pen(ripper::ImageRgba& image, float k) : out(image), scale(k) {}

    void put(int px, int py, uint8_t v) {
        if (px < 0 || py < 0 || px >= out.w || py >= out.h) return;
        uint8_t& a = out.px[(static_cast<size_t>(py) * static_cast<size_t>(out.w) + static_cast<size_t>(px)) * 4 + 3];
        a = std::max(a, v);
    }
    void box(float left, float top, float w, float h, uint8_t v) {
        const int x0 = static_cast<int>(std::lround(left * scale)), y0 = static_cast<int>(std::lround(top * scale));
        const int x1 = static_cast<int>(std::lround((left + w) * scale)), y1 = y0 + std::max(1, static_cast<int>(std::lround(h * scale)));
        for (int py = y0; py < y1; ++py)
            for (int px = x0; px < x1; ++px) put(px, py, v);
    }

    // It lives on the stack: nobody else keeps it.
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** p) override {
        const bool known = id == __uuidof(IUnknown) || id == __uuidof(IDWritePixelSnapping) || id == __uuidof(IDWriteTextRenderer);
        *p = known ? this : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* off) override { return *off = TRUE, S_OK; }
    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* m) override { return *m = {1, 0, 0, 1, 0, 0}, S_OK; }
    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* k) override { return *k = scale, S_OK; }
    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT left, FLOAT baseline, DWRITE_MEASURING_MODE, const DWRITE_GLYPH_RUN* run,
                                           const DWRITE_GLYPH_RUN_DESCRIPTION*, IUnknown*) override {
        if (!mine(baseline)) return S_OK;
        const float at = std::round(place(baseline) * scale) / scale;   // letters stand on whole pixels
        shell::detail::draw_glyph_run(*run, scale, x + left, at, [this](int px, int py, uint8_t v) { put(px, py, v); });
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*, IUnknown*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT left, FLOAT baseline, const DWRITE_STRIKETHROUGH* s, IUnknown*) override {
        if (mine(baseline)) box(x + left, place(baseline) + s->offset, s->width, s->thickness, 255);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*, BOOL, BOOL, IUnknown*) override { return S_OK; }

private:
    bool mine(float baseline) const { return static_cast<size_t>(std::max(0.0f, baseline) / line_height) == line; }
    float place(float baseline) const { return y + baseline - static_cast<float>(line) * line_height; }
};

} // namespace

std::vector<std::pair<size_t, float>> place_book_lines(std::span<const BookLine> lines, float page_height) {
    std::vector<std::pair<size_t, float>> out;
    size_t page = 0;
    float y = 0;
    for (const BookLine& l : lines) {
        if (y > 0) y += l.before;
        if (y > 0 && y + l.height > page_height) ++page, y = 0;
        out.emplace_back(page, y);
        y += l.height;
    }
    return out;
}

struct BookPages::Impl {
    struct Page {
        std::vector<Placed> lines;
        std::vector<BookPicture> pictures;
    };
    std::vector<Text> texts;
    std::vector<Page> pages{1};
};

BookPages::BookPages() : impl_(std::make_unique<Impl>()) {}
BookPages::~BookPages() = default;
size_t BookPages::count() const { return impl_->pages.size(); }

const std::vector<BookPicture>& BookPages::pictures(size_t page) const {
    static const std::vector<BookPicture> none;
    return page < impl_->pages.size() ? impl_->pages[page].pictures : none;
}

std::string BookPages::words(size_t page) const {
    std::wstring out;
    if (page >= impl_->pages.size()) return {};
    for (const Placed& p : impl_->pages[page].lines) {
        if (p.text == SIZE_MAX) continue;
        const Text& t = impl_->texts[p.text];
        if (p.line == 0 && !out.empty()) out += L'\n';
        out += t.words.substr(t.lines[p.line].first, t.lines[p.line].second);
    }
    return narrow(out);
}

struct BookPress::Impl {
    IDWriteFactory5* factory = shell::detail::dwrite_factory5();
    ComPtr<IDWriteInMemoryFontFileLoader> loader;
    ComPtr<IDWriteFontCollection1> fonts;   ///< the game's; null: Windows' own
    std::wstring family = L"Segoe UI";
    DWRITE_FONT_METRICS metrics{};

    explicit Impl(std::span<const uint8_t> font) {
        if (!factory) return;
        if (!font.empty() && !own(font)) fonts.Reset();
        ComPtr<IDWriteFontCollection> from = fonts;
        if (!from) static_cast<IDWriteFactory*>(factory)->GetSystemFontCollection(&from, FALSE);
        UINT32 at = 0;
        BOOL there = FALSE;
        ComPtr<IDWriteFontFamily> f;
        ComPtr<IDWriteFont> face;
        if (from && SUCCEEDED(from->FindFamilyName(family.c_str(), &at, &there)) && there && SUCCEEDED(from->GetFontFamily(at, &f)) &&
            SUCCEEDED(f->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &face)))
            face->GetMetrics(&metrics);
    }
    ~Impl() {
        fonts.Reset();
        if (loader && factory) factory->UnregisterFontFileLoader(loader.Get());
    }

    bool own(std::span<const uint8_t> font) {
        ComPtr<IDWriteFontFile> file;
        ComPtr<IDWriteFontSetBuilder1> builder;
        ComPtr<IDWriteFontSet> set;
        if (FAILED(factory->CreateInMemoryFontFileLoader(&loader)) || FAILED(factory->RegisterFontFileLoader(loader.Get()))) return loader.Reset(), false;
        // No owner object: the loader copies the bytes and frees them with itself.
        if (FAILED(loader->CreateInMemoryFontFileReference(factory, font.data(), static_cast<UINT32>(font.size()), nullptr, &file))) return false;
        if (FAILED(factory->CreateFontSetBuilder(&builder)) || FAILED(builder->AddFontFile(file.Get())) || FAILED(builder->CreateFontSet(&set)))
            return false;
        if (FAILED(factory->CreateFontCollectionFromFontSet(set.Get(), &fonts)) || fonts->GetFontFamilyCount() == 0) return false;
        ComPtr<IDWriteFontFamily1> first;
        ComPtr<IDWriteLocalizedStrings> names;
        UINT32 length = 0;
        if (FAILED(fonts->GetFontFamily(0, &first)) || FAILED(first->GetFamilyNames(&names)) || FAILED(names->GetStringLength(0, &length))) return false;
        std::wstring name(size_t{length} + 1, L'\0');
        if (FAILED(names->GetString(0, name.data(), length + 1))) return false;
        name.resize(length);
        family = std::move(name);
        return true;
    }

    ComPtr<IDWriteTextLayout> layout(const std::wstring& words, const Look& look, float width) const {
        ComPtr<IDWriteTextFormat> format;
        ComPtr<IDWriteTextLayout> out;
        IDWriteFactory* base = factory;   // the later factories' overloads hide this one
        if (!factory || FAILED(base->CreateTextFormat(family.c_str(), fonts.Get(), look.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                                      DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, look.size, L"en-us", &format)))
            return out;
        const float em = metrics.designUnitsPerEm ? look.size / metrics.designUnitsPerEm : 0;
        const float up = em ? metrics.ascent * em : look.size * 0.9f, down = em ? metrics.descent * em : look.size * 0.25f;
        format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, look.line, (look.line - up - down) / 2 + up);
        if (FAILED(factory->CreateTextLayout(words.c_str(), static_cast<UINT32>(words.size()), format.Get(), width, 1e6f, &out))) out.Reset();
        return out;
    }
};

BookPress::BookPress(std::span<const uint8_t> font) : impl_(std::make_shared<Impl>(font)) {}
BookPress::~BookPress() = default;
bool BookPress::own_font() const { return impl_->fonts != nullptr; }

std::shared_ptr<const BookPages> BookPress::lay(const std::vector<Block>& blocks) const {
    auto pages = std::make_shared<BookPages>();
    BookPages::Impl& out = *pages->impl_;
    std::vector<BookLine> lines;
    std::vector<Placed> what;               // by line
    std::vector<BookPicture> pictures;      // by line; no url: none
    const auto add = [&](float before, float height, Placed p, BookPicture picture = {}) {
        lines.push_back({before, height});
        what.push_back(p);
        pictures.push_back(std::move(picture));
    };
    for (size_t i = 0; i < blocks.size(); ++i) {
        const Block& b = blocks[i];
        const float before = i ? room(blocks[i - 1], b) : 0;
        if (b.kind == Kind::Rule) {
            add(before, kRuleHeight, {});
            continue;
        }
        if (b.kind == Kind::Picture) {
            add(before, kFrameHeight, {}, {b.url, kPageLeft, 0, kPageWidth, kFrameHeight});
            continue;
        }
        const Look look = look_of(b);
        const float left = b.kind == Kind::Item ? kIndent * static_cast<float>(std::clamp(b.level, 0, 4) + 1) : b.kind == Kind::Quote ? kIndent : 0;
        const float width = kPageWidth - left - (b.kind == Kind::Quote ? kIndent : 0);
        Text t;
        t.line_height = look.line;
        struct Range {
            DWRITE_TEXT_RANGE at;
            const book::Span* span;
        };
        std::vector<Range> ranges;
        for (const book::Span& s : b.spans) {
            const std::wstring w = widen(s.text);
            ranges.push_back({{static_cast<UINT32>(t.words.size()), static_cast<UINT32>(w.size())}, &s});
            t.words += w;
        }
        t.layout = impl_->layout(t.words, look, width);
        if (!t.layout) continue;
        for (const Range& r : ranges) {
            if (r.span->bold) t.layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, r.at);
            if (r.span->italic) t.layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, r.at);
            if (r.span->strike) t.layout->SetStrikethrough(TRUE, r.at);
            if (r.span->code) t.layout->SetFontCollection(nullptr, r.at), t.layout->SetFontFamilyName(L"Consolas", r.at);
        }
        if (b.kind == Kind::Item) {
            t.mark = impl_->layout(widen(b.mark), look, kIndent - 7);
            if (t.mark) t.mark->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        UINT32 count = 0;
        t.layout->GetLineMetrics(nullptr, 0, &count);
        std::vector<DWRITE_LINE_METRICS> metrics(count);
        if (!count || FAILED(t.layout->GetLineMetrics(metrics.data(), count, &count))) continue;
        uint32_t from = 0;
        for (size_t k = 0; k < metrics.size(); ++k) {
            t.lines.emplace_back(from, metrics[k].length);
            from += metrics[k].length;
            add(k ? 0 : before, look.line, {out.texts.size(), k, kPageLeft + left, 0});
        }
        out.texts.push_back(std::move(t));
    }
    const auto places = place_book_lines(lines, kPageHeight);
    if (!places.empty()) out.pages.resize(places.back().first + 1);
    for (size_t i = 0; i < places.size(); ++i) {
        auto& page = out.pages[places[i].first];
        const float y = kPageTop + places[i].second;
        if (!pictures[i].url.empty()) {
            pictures[i].y = y;
            page.pictures.push_back(std::move(pictures[i]));
        } else {
            what[i].y = y;
            page.lines.push_back(what[i]);
        }
    }
    return pages;
}

ripper::ImageRgba BookPress::draw(const BookPages& pages, size_t page, float scale) const {
    ripper::ImageRgba out;
    scale = std::clamp(scale, 0.25f, 8.0f);
    out.w = static_cast<int>(std::lround(kPaperWidth * scale)), out.h = static_cast<int>(std::lround(kPaperHeight * scale));
    out.px.assign(static_cast<size_t>(out.w) * static_cast<size_t>(out.h) * 4, 0);
    if (page >= pages.impl_->pages.size()) return out;
    Pen pen(out, scale);
    for (const Placed& p : pages.impl_->pages[page].lines) {
        if (p.text == SIZE_MAX) {
            pen.box(kPageLeft, p.y, kPageWidth, kRuleHeight, 110);
            continue;
        }
        const Text& t = pages.impl_->texts[p.text];
        pen.line_height = t.line_height, pen.x = p.x, pen.y = p.y, pen.line = p.line;
        t.layout->Draw(nullptr, &pen, 0, 0);
        if (p.line == 0 && t.mark) {
            pen.x = p.x - kIndent;
            t.mark->Draw(nullptr, &pen, 0, 0);
        }
    }
    return out;
}

} // namespace castlemist::ui
