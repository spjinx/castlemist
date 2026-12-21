/// @file
/// @brief The web browser viewers' chips, rows, facts and labels
///        (castlemist/ui/shell_web.h), and the bridge to the classic pane.

#include "castlemist/ui/shell_web.h"

#include "detail/app_state.h"

#include "castlemist/format/sdk_image.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>

namespace castlemist::ui::shell {

namespace web = castlemist::format::web;

WebDoc web_doc_of(const uint8_t* d, size_t n) {
    if (!d || n == 0) return WebDoc::None;
    if (web::is_icu_common(d, n)) return WebDoc::Icu;
    if (web::is_swf(d, n)) return WebDoc::Swf;
    if (web::is_v8_snapshot(d, n)) return WebDoc::V8;
    if (web::is_pak(d, n)) return WebDoc::Pak;
    return WebDoc::None;
}

// ----------------------------------------------------------------- labels --

std::string web_size_label(uint64_t bytes) {
    char b[32];
    if (bytes < 1024) {
        std::snprintf(b, sizeof b, "%llu B", static_cast<unsigned long long>(bytes));
        return b;
    }
    const char* units[] = {"KiB", "MiB", "GiB"};
    double v = double(bytes) / 1024.0;
    int u = 0;
    while (v >= 1024.0 && u < 2) {
        v /= 1024.0;
        ++u;
    }
    if (v < 10) std::snprintf(b, sizeof b, "%.2f %s", v, units[u]);
    else if (v < 100) std::snprintf(b, sizeof b, "%.1f %s", v, units[u]);
    else std::snprintf(b, sizeof b, "%.0f %s", v, units[u]);
    return b;
}

std::string web_count_label(uint64_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

// ------------------------------------------------------------------ chips --

namespace {

/// A character's advance in Segoe UI at 12 px, roughly, rounded up.
float glyph_px(char c) {
    if (std::strchr("il.,:;'|!", c)) return 3.5f;
    if (std::strchr("ftjrI()[] ", c)) return 4.5f;
    if (std::strchr("mwMW", c)) return 10.0f;
    if (c >= 'A' && c <= 'Z') return 8.0f;
    return 7.0f;
}

float text_px(const std::string& s) {
    float w = 0;
    for (char c : s) w += glyph_px(c);
    return w;
}

} // namespace

float web_chip_width(const std::string& label, const std::string& count) {
    // web.slint's WebChip: 9 px each side, 5 px between label and "(count)".
    float w = 18.0f + text_px(label);
    if (!count.empty()) w += 5.0f + text_px("(" + count + ")");
    return w;
}

std::vector<std::pair<float, float>> web_chip_layout(const std::vector<float>& widths, float strip_width, float& height) {
    // web.slint's ChipStrip: 10 px padding at the sides, 4 px between chips, 26 px
    // chips on 30 px lines, 4 px above the first.
    constexpr float kPad = 10, kGap = 4, kLine = 30, kTop = 4;
    std::vector<std::pair<float, float>> out;
    out.reserve(widths.size());
    float x = kPad, y = kTop;
    for (float w : widths) {
        if (x > kPad && x + w > strip_width - kPad) {
            x = kPad;
            y += kLine;
        }
        out.emplace_back(x, y);
        x += w + kGap;
    }
    height = y + kLine;
    return out;
}

static std::map<std::string, size_t> icu_tree_counts(const web::IcuData& icu) {
    std::map<std::string, size_t> seen;
    for (const web::IcuEntry& e : icu.entries) ++seen[e.tree];
    return seen;
}

std::vector<std::string> icu_trees(const web::IcuData& icu) {
    const auto seen = icu_tree_counts(icu);
    std::vector<std::string> out;
    for (const auto& [t, c] : seen) out.push_back(t);   // "" sorts first: the root tree
    return out;
}

std::vector<WebChip> icu_chips(const web::IcuData& icu) {
    std::vector<WebChip> out;
    out.push_back({"All", icu.entries.size(), -1});
    int key = 0;
    for (const auto& [tree, count] : icu_tree_counts(icu))
        out.push_back({tree.empty() ? "(root)" : tree, count, key++});
    return out;
}

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    const size_t b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

} // namespace

std::vector<size_t> icu_filter(const web::IcuData& icu, int key, const std::string& filter) {
    const auto trees = key >= 0 ? icu_trees(icu) : std::vector<std::string>{};
    const bool any_tree = key < 0 || key >= static_cast<int>(trees.size());
    const std::string want = lower(trim(filter));
    std::vector<size_t> out;
    for (size_t i = 0; i < icu.entries.size(); ++i) {
        const web::IcuEntry& e = icu.entries[i];
        if (!any_tree && e.tree != trees[static_cast<size_t>(key)]) continue;
        if (!want.empty() && lower(e.name).find(want) == std::string::npos) continue;
        out.push_back(i);
    }
    return out;
}

std::vector<WebChip> pak_chips(const web::PakFile& pak) {
    std::vector<size_t> count(static_cast<size_t>(web::PakKind::Count), 0);
    for (const web::PakEntry& e : pak.entries) ++count[static_cast<size_t>(e.kind)];
    std::vector<WebChip> kinds;
    for (size_t k = 0; k < count.size(); ++k)
        if (count[k]) kinds.push_back({web::pak_kind_label(static_cast<web::PakKind>(k)), count[k], static_cast<int>(k)});
    std::stable_sort(kinds.begin(), kinds.end(), [](const WebChip& a, const WebChip& b) { return a.count > b.count; });
    std::vector<WebChip> out;
    out.push_back({"All", pak.entries.size(), -1});
    out.insert(out.end(), kinds.begin(), kinds.end());
    return out;
}

std::vector<size_t> pak_filter(const web::PakFile& pak, int key, const std::string& filter) {
    const std::string want = trim(filter);
    std::vector<size_t> out;
    for (char c : want)
        if (c < '0' || c > '9') return out;
    out.reserve(pak.entries.size());
    for (size_t i = 0; i < pak.entries.size(); ++i) {
        const web::PakEntry& e = pak.entries[i];
        if (key >= 0 && static_cast<int>(e.kind) != key) continue;
        if (!want.empty() && std::to_string(e.id).compare(0, want.size(), want) != 0) continue;
        out.push_back(i);
    }
    // Resources and aliases each run by id: merge them into one ascending list.
    std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) { return pak.entries[a].id < pak.entries[b].id; });
    return out;
}

// ------------------------------------------------------------------- rows --

WebRow icu_row(const web::IcuData& icu, size_t index) {
    WebRow r;
    if (index >= icu.entries.size()) return r;
    const web::IcuEntry& e = icu.entries[index];
    r.name = e.name;
    r.kind = web::icu_item_kind(e.name);
    r.size = web_size_label(e.size);
    return r;
}

WebRow pak_row(const web::PakFile& pak, size_t index) {
    WebRow r;
    if (index >= pak.entries.size()) return r;
    const web::PakEntry& e = pak.entries[index];
    r.name = std::to_string(e.id);
    r.kind = web::pak_kind_label(e.kind);
    r.size = web_size_label(e.size ? e.size : e.stored);
    std::string note;
    if (e.alias_of >= 0) note = "alias of " + std::to_string(pak.entries[static_cast<size_t>(e.alias_of)].id);
    if (e.packing != web::Packing::None) note += (note.empty() ? "" : ", ") + std::string(web::packing_label(e.packing));
    if (!e.note.empty()) note += (note.empty() ? "" : ", ") + e.note;
    r.note = note;
    r.muted = e.kind == web::PakKind::Binary;
    return r;
}

// ------------------------------------------------------------------ facts --

std::vector<WebFact> v8_facts(const web::V8Snapshot& s, size_t size) {
    std::vector<WebFact> f;
    char hex[16];
    std::snprintf(hex, sizeof hex, "0x%08x", s.checksum);
    f.push_back({"V8 version", s.version, true, false, ""});
    if (s.chromium)
        f.push_back({"Chromium (inferred)", std::to_string(s.chromium), false, false,
                     "Derived from the V8 version: Chromium M ships V8 (M / 10).(M % 10) since Chromium 60"});
    f.push_back({"Contexts", std::to_string(s.contexts), false, false, ""});
    f.push_back({"Rehashable", s.rehashable ? "Yes" : "No", false, false, ""});
    f.push_back({"Checksum", std::string(hex) + (s.checksum_ok ? "  (matches)" : "  (does not match the data)"), true, false,
                 "Adler-32 started at 0 over every byte after the checksum, computed here"});
    f.push_back({"Size", web_size_label(size), false, false, ""});
    if (s.magic) {
        f.push_back({"External references", std::to_string(s.external_refs), false, false,
                     "The serialized-data magic at every section is 0xC0DE0000 xor this count"});
    }
    return f;
}

std::vector<WebFact> swf_facts(const web::SwfMovie& m) {
    std::vector<WebFact> f;
    f.push_back({"SWF version", std::to_string(m.version), false, false, ""});
    f.push_back({"Compression", m.compression == 'C' ? "zlib (CWS)" : m.compression == 'Z' ? "LZMA (ZWS)" : "none (FWS)", false,
                 false, ""});
    f.push_back({"Uncompressed size", web_size_label(m.file_length), false, false, ""});
    if (!m.ok) return f;
    f.push_back({"Stage", std::to_string((m.xmax - m.xmin) / 20) + " × " + std::to_string((m.ymax - m.ymin) / 20), false,
                 false, ""});
    char rate[16];
    std::snprintf(rate, sizeof rate, "%g fps", m.frame_rate);
    f.push_back({"Frame rate", rate, false, false, ""});
    f.push_back({"Frames", std::to_string(m.frames), false, false, ""});
    if (m.has_background) {
        char c[16];
        std::snprintf(c, sizeof c, "#%06X", m.background);
        f.push_back({"Background", c, true, false, ""});
    }
    f.push_back({"ActionScript", m.as3 ? "3 (AVM2)" : m.as1_actions ? "1/2 (AVM1)" : "none", false, false, ""});
    if (!m.symbol_classes.empty()) {
        std::string s;
        for (const std::string& c : m.symbol_classes) s += (s.empty() ? "" : ", ") + c;
        f.push_back({"Classes", s, true, false, "The SymbolClass tag: the movie's own ActionScript classes"});
    }
    if (!m.title.empty()) f.push_back({"Title", m.title, false, false, "dc:title in the movie's metadata"});
    f.push_back({"Tags", std::to_string(m.tags.size()) + (m.tags_complete ? "" : " (the list stops early)"), false, false, ""});
    std::string shown;
    auto add = [&](size_t n, const char* what) {
        if (n) shown += (shown.empty() ? "" : ", ") + std::to_string(n) + " " + what;
    };
    add(m.shapes, m.shapes == 1 ? "shape" : "shapes");
    add(m.sprites, m.sprites == 1 ? "sprite" : "sprites");
    add(m.texts, m.texts == 1 ? "text" : "texts");
    add(m.bitmaps, m.bitmaps == 1 ? "bitmap" : "bitmaps");
    add(m.fonts, m.fonts == 1 ? "font" : "fonts");
    add(m.sounds, m.sounds == 1 ? "sound" : "sounds");
    add(m.videos, m.videos == 1 ? "video" : "videos");
    add(m.buttons, m.buttons == 1 ? "button" : "buttons");
    f.push_back({"Display content", shown.empty() ? "none (no shapes, bitmaps, texts or sounds)" : shown, false, false, ""});
    return f;
}

std::string swf_playback_note(const web::SwfMovie& m) {
    if (!m.ok) return "The movie did not read: " + m.error;
    std::string s;
    if (m.shapes + m.bitmaps + m.texts + m.sprites == 0 && m.first_frame_placements == 0) {
        s = "Frame 1 places nothing on the stage: everything this movie shows is drawn by its ActionScript";
        if (!m.symbol_classes.empty()) s += " (class " + m.symbol_classes.front() + ")";
        s += " when a Flash runtime runs it. Castlemist does not run ActionScript, so only the stage and its "
             "background colour are drawn here.";
        if (std::find(m.abc_packages.begin(), m.abc_packages.end(), "flash.external") != m.abc_packages.end())
            s += " The script expects a host page to call it through ExternalInterface, so a Flash runtime such as "
                 "Ruffle may show little when given the exported file on its own.";
        else
            s += " You can try the exported file in a Flash runtime such as Ruffle.";
    } else {
        s = "This movie defines " + std::to_string(m.shapes) + " shapes and places " + std::to_string(m.first_frame_placements) +
            " objects in frame 1. Castlemist shows the stage. You can try the exported file "
            "in a Flash runtime such as Ruffle.";
    }
    return s;
}

std::string swf_outline(const web::SwfMovie& m, size_t limit) {
    constexpr std::string_view cut = "\n... outline cut short\n";
    const size_t budget = limit > cut.size() ? limit - cut.size() : 0;
    std::string s;
    auto add = [&](std::string_view text) {
        if (text.size() > budget - s.size()) return false;
        s += text;
        return true;
    };
    auto list = [&](const std::vector<std::string>& values, std::string_view heading) {
        if (values.empty()) return true;
        if (!add(heading)) return false;
        for (const auto& value : values)
            if (!add("  ") || !add(value) || !add("\n")) return false;
        return true;
    };
    auto write = [&] {
        if (!add("Tags (" + std::to_string(m.tags.size()) + ")\n")) return false;
        for (const web::SwfTag& t : m.tags) {
            char line[96];
            std::snprintf(line, sizeof line, "  %-28s %6u bytes\n", web::swf_tag_name(t.code).c_str(), t.length);
            if (!add(line)) return false;
        }
        if (!list(m.frame_labels, "\nFrame labels\n") ||
            !list(m.symbol_classes, "\nClasses (SymbolClass)\n") ||
            !list(m.abc_packages, "\nPackages its ActionScript names\n")) return false;
        if (!m.abc_strings.empty()) {
            if (!add("\nActionScript string pool (" + std::to_string(m.abc_strings.size()) +
                     (m.abc_complete ? ")\n" : ", cut short)\n"))) return false;
            for (const auto& str : m.abc_strings) {
                if (!add("  ")) return false;
                size_t from = 0;
                while (from < str.size()) {
                    const size_t end = str.find_first_of("\r\n", from);
                    if (end == std::string::npos) {
                        if (!add(std::string_view(str).substr(from))) return false;
                        break;
                    }
                    if (!add(std::string_view(str).substr(from, end - from)) ||
                        !add(str[end] == '\n' ? "\\n" : "\\r")) return false;
                    from = end + 1;
                }
                if (!add("\n")) return false;
            }
        }
        return !m.has_metadata || (add("\nMetadata\n") && add(m.metadata) && add("\n"));
    };
    if (!write()) s += cut.substr(0, limit - s.size());
    return s;
}

// --------------------------------------------------------------- contents --

std::string web_hex_dump(const uint8_t* d, size_t n, size_t limit) {
    std::string s;
    const size_t shown = std::min(n, limit);
    s.reserve(shown / 16 * 78 + 64);
    char line[96];
    for (size_t at = 0; at < shown; at += 16) {
        int k = std::snprintf(line, sizeof line, "%08zX  ", at);
        std::string ascii;
        for (size_t i = 0; i < 16; ++i) {
            if (at + i < shown) {
                k += std::snprintf(line + k, sizeof line - static_cast<size_t>(k), "%02X ", d[at + i]);
                ascii.push_back(d[at + i] >= 32 && d[at + i] < 127 ? static_cast<char>(d[at + i]) : '.');
            } else {
                k += std::snprintf(line + k, sizeof line - static_cast<size_t>(k), "   ");
            }
            if (i == 7) line[k++] = ' ';
        }
        line[k] = '\0';
        s += line;
        s += " ";
        s += ascii;
        s += "\n";
    }
    if (n > shown) s += "… " + web_count_label(n - shown) + " more bytes not shown\n";
    if (n == 0) s = "(empty)\n";
    return s;
}

bool probe_image_size(const uint8_t* d, size_t n, uint32_t& width, uint32_t& height) {
    width = height = 0;
    if (img::is_avif(d, n)) return img::avif_size(d, n, width, height);
    auto be16 = [&](size_t at) { return uint32_t(d[at]) << 8 | d[at + 1]; };
    auto be32 = [&](size_t at) { return be16(at) << 16 | be16(at + 2); };
    auto le16 = [&](size_t at) { return uint32_t(d[at]) | uint32_t(d[at + 1]) << 8; };
    if (n >= 24 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G' && std::memcmp(d + 12, "IHDR", 4) == 0) {
        width = be32(16);
        height = be32(20);
    } else if (n >= 10 && std::memcmp(d, "GIF8", 4) == 0) {
        width = le16(6);
        height = le16(8);
    } else if (n >= 30 && std::memcmp(d, "RIFF", 4) == 0 && std::memcmp(d + 8, "WEBP", 4) == 0) {
        if (std::memcmp(d + 12, "VP8X", 4) == 0) {
            width = 1 + (uint32_t(d[24]) | uint32_t(d[25]) << 8 | uint32_t(d[26]) << 16);
            height = 1 + (uint32_t(d[27]) | uint32_t(d[28]) << 8 | uint32_t(d[29]) << 16);
        } else if (std::memcmp(d + 12, "VP8 ", 4) == 0) {
            width = le16(26) & 0x3FFF;
            height = le16(28) & 0x3FFF;
        } else if (std::memcmp(d + 12, "VP8L", 4) == 0 && d[20] == 0x2F) {
            const uint32_t b = uint32_t(d[21]) | uint32_t(d[22]) << 8 | uint32_t(d[23]) << 16 | uint32_t(d[24]) << 24;
            width = 1 + (b & 0x3FFF);
            height = 1 + ((b >> 14) & 0x3FFF);
        }
    } else if (n >= 4 && d[0] == 0xFF && d[1] == 0xD8) {
        // The first start-of-frame marker (SOF0..SOF15 but DHT, JPG and DAC).
        size_t at = 2;
        while (at + 9 < n) {
            if (d[at] != 0xFF) return false;
            const uint8_t marker = d[at + 1];
            if (marker == 0xFF) {
                ++at;
                continue;
            }
            const uint32_t len = be16(at + 2);
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                height = be16(at + 5);
                width = be16(at + 7);
                break;
            }
            if (len < 2) return false;
            at += 2 + len;
        }
    }
    return width > 0 && height > 0;
}

bool web_decode_image(const uint8_t* d, size_t n, ImagePixels& out, std::string& why) {
    uint32_t w = 0, h = 0;
    const bool avif = img::is_avif(d, n);
    bool too_large = false;
    const bool sized = avif ? img::avif_size(d, n, w, h, &too_large) : probe_image_size(d, n, w, h);
    if (!sized) {
        why = too_large ? "the image is too large to decode" : "the image header does not say its size";
        return false;
    }
    if (w > kMaxWebImageDimension || h > kMaxWebImageDimension ||
        (avif && uint64_t(w) * h > img::kMaxAvifPixels)) {
        why = "the image declares " + std::to_string(w) + " × " + std::to_string(h) + " pixels, more than this viewer decodes";
        return false;
    }
    std::optional<castlemist::img::Image> im = castlemist::img::decode(d, n, kMaxWebImageDimension);
    if (!im || im->width == 0 || im->height == 0 || im->rgba.size() < size_t(im->width) * im->height * 4) {
        why = "the image did not decode";
        return false;
    }
    out.width = static_cast<int>(im->width);
    out.height = static_cast<int>(im->height);
    out.format = im->format;
    out.rgba = std::make_shared<const std::vector<uint8_t>>(std::move(im->rgba));
    return true;
}

TextLang pak_text_lang(web::PakKind kind) {
    if (!web::pak_kind_is_text(kind)) return TextLang::Plain;
    return text_language(static_cast<core::TextKind>(kind));
}

// ----------------------------------------------------------------- bridge --

WebDoc web_doc_kind() {
    if (!g_app || !g_app->has_loaded_entry) return WebDoc::None;
    if (!g_app->current_web_kind) {
        const auto& b = g_app->current_entry().decompressed;
        g_app->current_web_kind = web_doc_of(b.data(), b.size());
    }
    return *g_app->current_web_kind;
}

WebDocEntry web_doc_entry() {
    WebDocEntry e;
    e.kind = web_doc_kind();
    if (e.kind == WebDoc::None) return e;
    e.base = g_app->loose_path.empty() ? g_app->current_mft_index + 1 : 0;
    e.bytes = std::shared_ptr<const std::vector<uint8_t>>(g_app->current_entry_owner,
                                                         &g_app->current_entry().decompressed);
    return e;
}

} // namespace castlemist::ui::shell
