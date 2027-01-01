#include "castlemist/ui/char_editor_source.h"

#include <algorithm>
#include <bit>

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"

namespace castlemist::ui::char_editor {

namespace {

constexpr std::string_view kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string_view trim(std::string_view s) {
    // ASCII white space and U+00A0 (UTF-8 C2 A0), from both ends.
    for (;;) {
        if (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
            s.remove_prefix(1);
        } else if (s.size() >= 2 && (uint8_t)s[0] == 0xC2 && (uint8_t)s[1] == 0xA0) {
            s.remove_prefix(2);
        } else {
            break;
        }
    }
    for (;;) {
        if (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
            s.remove_suffix(1);
        } else if (s.size() >= 2 && (uint8_t)s[s.size() - 2] == 0xC2 && (uint8_t)s.back() == 0xA0) {
            s.remove_suffix(2);
        } else {
            break;
        }
    }
    return s;
}

std::string encode_base64(const std::vector<uint8_t>& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); i += 3) {
        const uint32_t n = (uint32_t)in[i] << 16 | (i + 1 < in.size() ? (uint32_t)in[i + 1] << 8 : 0u) |
                           (i + 2 < in.size() ? (uint32_t)in[i + 2] : 0u);
        out += kBase64[n >> 18 & 63];
        out += kBase64[n >> 12 & 63];
        out += i + 1 < in.size() ? kBase64[n >> 6 & 63] : '=';
        out += i + 2 < in.size() ? kBase64[n & 63] : '=';
    }
    return out;
}

uint32_t le(const std::vector<uint8_t>& b, size_t at, size_t n) {
    uint32_t v = 0;
    for (size_t i = 0; i < n; ++i) v |= (uint32_t)b[at + i] << (8 * i);
    return v;
}

Pasted reject(std::string why) {
    Pasted p;
    p.error = std::move(why);
    return p;
}

void add_unique(std::vector<uint32_t>& out, uint32_t v) {
    if (v && std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
}

/// One appearance (skin or outfit) for the slot: a skin in a Composite slot through
/// the race's piece; otherwise (or with no piece) its own model assets.
Resolution appearance_models(Slot slot, uint32_t content_type, uint32_t id, const Lookups& lk) {
    Resolution r;
    r.appearance = id;
    if (content_type == cmap::CONTENT_TYPE_OUTFIT) {
        const std::string name = "outfit " + std::to_string(id);
        r.outfit = true;
        if (slot != Slot::Outfit) {
            r.note = name + " goes in the Outfit slot";
            return r;
        }
        if (lk.outfit_models)
            for (uint32_t m : lk.outfit_models(id)) add_unique(r.models, m);
        r.note = r.models.empty() ? name + " is not made for this race"
                                  : name + " -> " + std::to_string(r.models.size()) + (r.models.size() == 1 ? " piece" : " pieces");
        return r;
    }
    const char* what = "skin";
    if (!castlemist::render::character::is_socket_slot(slot) &&
        lk.skin_token && lk.race_models) {
        if (const uint64_t token = lk.skin_token(id)) {
            for (uint32_t m : lk.race_models(token, slot)) add_unique(r.models, m);
            if (!r.models.empty()) {
                r.note = std::string(what) + " " + std::to_string(id) + " -> this race's piece";
                return r;
            }
            // A Composite appearance is worn only as the race's own piece: its model
            // assets are some race's mesh, and may be another slot's.
            r.note = lk.race_models(token, Slot::Outfit).empty()
                         ? std::string(what) + " " + std::to_string(id) + " has no piece for this race"
                         : std::string(what) + " " + std::to_string(id) + " is a piece for another slot";
            return r;
        }
    }
    if (lk.assets)
        for (uint32_t f : lk.assets(content_type, id))
            if (!lk.is_model || lk.is_model(f)) add_unique(r.models, f);
    r.note = r.models.empty() ? std::string(what) + " " + std::to_string(id) + " has no model for this slot and race"
                              : std::string(what) + " " + std::to_string(id) + " -> its model";
    return r;
}

Resolution item_models(Slot slot, uint32_t item, uint32_t link_skin, const Lookups& lk) {
    if (link_skin) {
        Resolution r = appearance_models(slot, cmap::CONTENT_TYPE_SKIN, link_skin, lk);
        if (r.ok()) {
            r.note = "item " + std::to_string(item) + " (link skin) -> " + r.note;
            return r;
        }
    }
    std::vector<std::pair<uint32_t, uint32_t>> grants;
    if (lk.item_appearances) grants = lk.item_appearances(item);
    for (const auto& [type, id] : grants) {
        if (type != cmap::CONTENT_TYPE_SKIN && type != cmap::CONTENT_TYPE_OUTFIT) continue;
        Resolution r = appearance_models(slot, type, id, lk);
        if (r.ok()) {
            r.note = "item " + std::to_string(item) + " -> " + r.note;
            return r;
        }
    }
    Resolution none;
    none.outfit = slot != Slot::Outfit && std::any_of(grants.begin(), grants.end(),
                                                      [](const auto& g) { return g.first == cmap::CONTENT_TYPE_OUTFIT; });
    if (none.outfit) {
        none.note = "item " + std::to_string(item) + " is an outfit: it goes in the Outfit slot";
        return none;
    }
    none.note = grants.empty() ? "item " + std::to_string(item) + " grants no appearance (or no content map)"
                               : "item " + std::to_string(item) + " grants nothing with a model for this slot";
    return none;
}

} // namespace

const char* source_label(SourceKind kind) {
    switch (kind) {
        case SourceKind::ModelFile: return "Model file";
        case SourceKind::Skin:      return "Skin id";
        case SourceKind::Item:      return "Item id";
        case SourceKind::ChatLink:  return "Chat link";
        case SourceKind::Outfit:    return "Outfit id";
        default:                    return "";
    }
}

Pasted parse_pasted(std::string_view utf8) {
    std::string_view s = trim(utf8);
    if (s.empty()) return reject("empty");
    if (s.find_first_not_of("0123456789") == std::string_view::npos) {
        uint32_t v = 0;
        for (char c : s) {
            const uint32_t d = (uint32_t)(c - '0');
            if (v > (UINT32_MAX - d) / 10) return reject("number too large");
            v = v * 10 + d;
        }
        if (v == 0) return reject("0 is not an id");
        Pasted p;
        p.kind = Pasted::Kind::Number;
        p.id = v;
        return p;
    }
    if (s.size() >= 3 && s.substr(0, 2) == "[&" && s.back() == ']') {
        s = s.substr(2, s.size() - 3);
    } else if (!s.empty() && s.front() == '&') {
        s.remove_prefix(1);
    }
    // Canonical base64 only: the alphabet, then at most two '=' at the very end.
    const size_t body = s.find_last_not_of('=') + 1;
    if (body == 0 || s.size() - body > 2) return reject("not a chat link");
    if (s.substr(0, body).find_first_not_of(kBase64) != std::string_view::npos) return reject("not a chat link");
    if (body % 4 == 1) return reject("not a chat link");
    if (s.size() != body && s.size() % 4 != 0) return reject("bad padding");
    const castlemist::chat::Decoded d = castlemist::chat::decode("[&" + std::string(s) + "]");
    if (!d.ok) return reject(d.error.empty() ? "not a chat link" : d.error);
    // Re-encoding must give the same text: no slack bits, no padding where none belongs.
    std::string canon = encode_base64(d.raw);
    std::string given(s);
    while (!canon.empty() && canon.back() == '=') canon.pop_back();
    while (!given.empty() && given.back() == '=') given.pop_back();
    if (canon != given) return reject("not canonical base64");

    const std::vector<uint8_t>& b = d.raw;
    Pasted p;
    switch (b[0]) {
        case 0x0A:
        case 0x0B: {
            if (b.size() != 5) return reject("a skin or outfit link is 5 bytes");
            if (b[4] != 0) return reject("reserved byte is not 0");
            p.id = le(b, 1, 3);
            if (!p.id) return reject("id 0");
            p.kind = b[0] == 0x0A ? Pasted::Kind::SkinLink : Pasted::Kind::OutfitLink;
            return p;
        }
        case 0x02: {
            if (b.size() < 6) return reject("truncated item link");
            const uint8_t qty = b[1], flags = b[5];
            if (!qty) return reject("quantity 0");
            const int ids = std::popcount((unsigned)(flags & 0xE0));
            // Keys of locked texts, not used here. One for a text the item does not have is left out.
            const int keys = std::popcount((unsigned)(flags & 0x1F));
            const size_t head = 6 + 4 * (size_t)ids;
            if (b.size() < head || (b.size() - head) % 8 || b.size() - head > 8 * (size_t)keys) return reject("item link length does not match its flags");
            p.id = le(b, 2, 3);
            if (!p.id) return reject("item id 0");
            for (int i = 0; i < ids; ++i) {
                const size_t at = 6 + 4 * (size_t)i;
                if (b[at + 3] != 0) return reject("reserved byte is not 0");
                const uint32_t v = le(b, at, 3);
                if (!v) return reject("skin or upgrade id 0");
                if (i == 0 && (flags & 0x80)) p.item_skin = v;
            }
            p.kind = Pasted::Kind::ItemLink;
            return p;
        }
        default:
            return reject("not a skin, outfit or item link (" + d.type + ")");
    }
}

Resolution resolve_source(Slot slot, SourceKind kind, std::string_view text, const Lookups& lk) {
    const Pasted p = parse_pasted(text);
    Resolution r;
    if (!p.ok()) {
        r.note = "rejected: " + p.error;
        return r;
    }
    if (p.kind == Pasted::Kind::Number && kind == SourceKind::ChatLink) {
        r.note = "rejected: expected a chat link";
        return r;
    }
    switch (p.kind) {
        case Pasted::Kind::SkinLink:
            r = appearance_models(slot, cmap::CONTENT_TYPE_SKIN, p.id, lk);
            r.note = "skin link: " + r.note;
            return r;
        case Pasted::Kind::OutfitLink:
            r = appearance_models(slot, cmap::CONTENT_TYPE_OUTFIT, p.id, lk);
            r.note = "outfit link: " + r.note;
            return r;
        case Pasted::Kind::ItemLink:
            r = item_models(slot, p.id, p.item_skin, lk);
            r.note = "item link: " + r.note;
            return r;
        default:
            break;
    }
    switch (kind) {
        case SourceKind::ModelFile:
            if (lk.is_model && !lk.is_model(p.id)) {
                r.note = "file " + std::to_string(p.id) + " is not a model";
                return r;
            }
            r.models.push_back(p.id);
            r.note = "model file " + std::to_string(p.id);
            return r;
        case SourceKind::Skin:
            return appearance_models(slot, cmap::CONTENT_TYPE_SKIN, p.id, lk);
        case SourceKind::Item:
            return item_models(slot, p.id, 0, lk);
        case SourceKind::Outfit:
            return appearance_models(slot, cmap::CONTENT_TYPE_OUTFIT, p.id, lk);
        default:
            r.note = "rejected: unknown source";
            return r;
    }
}

uint32_t step_candidate(const std::vector<uint32_t>& candidates, uint32_t current, int step) {
    if (candidates.empty()) return 0;
    const auto it = std::find(candidates.begin(), candidates.end(), current);
    const long n = (long)candidates.size();
    if (it == candidates.end()) return step >= 0 ? candidates.front() : candidates.back();
    long i = (long)(it - candidates.begin()) + (step >= 0 ? 1 : -1);
    i = ((i % n) + n) % n;
    return candidates[(size_t)i];
}

} // namespace castlemist::ui::char_editor
