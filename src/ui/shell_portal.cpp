/// @file
/// @brief The portal viewer's rows and the content database's XML
///        (castlemist/ui/shell_portal.h): pure, no archive, no Slint.

#include "castlemist/ui/shell_portal.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <optional>

#include "castlemist/format/content_objects.h"
#include "castlemist/format/content_schema.h"

namespace castlemist::ui::shell {
namespace {

namespace fmt = castlemist::format;

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool contains(const std::string& hay, const std::string& needle_lower) {
    return needle_lower.empty() || lower(hay).find(needle_lower) != std::string::npos;
}

std::string hex(uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

std::string plural(size_t n, const char* one, const char* many) {
    return portal_number(static_cast<int64_t>(n)) + " " + (n == 1 ? one : many);
}

} // namespace

// ---------------------------------------------------------------- labels --

std::string portal_number(int64_t v) {
    const bool neg = v < 0;
    uint64_t u = neg ? static_cast<uint64_t>(-(v + 1)) + 1 : static_cast<uint64_t>(v);
    std::string digits = std::to_string(u), out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out.push_back(',');
        out.push_back(digits[i]);
    }
    return neg ? "-" + out : out;
}

std::string portal_position(const float p[3]) {
    std::string s;
    for (int k = 0; k < 3; ++k) {
        if (k) s += ", ";
        s += std::isfinite(p[k]) ? portal_number(static_cast<int64_t>(std::lround(p[k]))) : "?";
    }
    return s;
}

std::string portal_token(uint32_t token) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08x", token);
    return b;
}

// ------------------------------------------------------------------ rows --

std::vector<PortalMapRow> portal_map_rows(const fmt::PortalManifest& m, const std::string& filter,
                                          const std::function<std::string(int)>& codename) {
    std::vector<PortalMapRow> out;
    const std::string f = lower(filter);
    for (size_t i = 0; i < m.maps.size(); ++i) {
        const fmt::PortalMap& map = m.maps[i];
        PortalMapRow r;
        r.map = static_cast<int>(i);
        r.label = fmt::portal_map_label(m, map);
        if (codename) r.codename = codename(r.map);
        if (!contains(r.label, f) && !contains(r.codename, f)) continue;
        r.sub = plural(map.starts.size(), "start", "starts") + " · " + plural(map.model_count, "model", "models");
        out.push_back(std::move(r));
    }
    return out;
}

std::string portal_summary(const fmt::PortalManifest& m, size_t shown) {
    if (shown != m.maps.size())
        return portal_number(static_cast<int64_t>(shown)) + " of " + plural(m.maps.size(), "map", "maps");
    return plural(m.maps.size(), "map", "maps") + " · " + plural(m.start_count, "start point", "start points") +
           " · " + plural(m.model_count, "model", "models");
}

PortalTypeCounts portal_type_counts(const fmt::PortalStart& s, const PortalKindOf& kind_of) {
    PortalTypeCounts c;
    for (const fmt::PortalModel& pm : s.models) {
        ++c.total;
        if (!kind_of) continue;
        const std::string k = kind_of(pm.file_id);
        if (k == "static") ++c.statics;
        else if (k == "animated") ++c.animated;
        else if (k == "skeleton") ++c.skeleton;
        else ++c.other;
    }
    return c;
}

std::vector<PortalStartRow> portal_start_rows(const fmt::PortalMap& map, const PortalKindOf& kind_of) {
    std::vector<PortalStartRow> out;
    for (size_t i = 0; i < map.starts.size(); ++i) {
        const fmt::PortalStart& s = map.starts[i];
        const PortalTypeCounts c = portal_type_counts(s, kind_of);
        PortalStartRow r;
        r.start = static_cast<int>(i);
        r.token = portal_token(s.token);
        r.position = portal_position(s.position);
        r.radius = std::isfinite(s.radius) ? portal_number(std::lround(s.radius)) : "?";
        r.total = portal_number(static_cast<int64_t>(c.total));
        auto chip = [](size_t n, const char* what) { return n ? portal_number(static_cast<int64_t>(n)) + " " + what : std::string(); };
        r.statics = chip(c.statics, "static");
        r.animated = chip(c.animated, "animated");
        r.skeleton = chip(c.skeleton, "skeleton");
        r.other = chip(c.other, "other");
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<PortalRedirectorRow> portal_redirector_rows(const fmt::PortalManifest& m, const fmt::PortalMap& map) {
    std::vector<PortalRedirectorRow> out;
    for (const fmt::PortalRedirector& d : map.redirectors) {
        PortalRedirectorRow r;
        r.target = m.version >= 2 ? fmt::content_map_guid_text(d.guid) : "map " + std::to_string(d.map_id);
        r.token = portal_token(d.token);
        r.position = portal_position(d.position);
        r.radius = std::isfinite(d.radius) ? portal_number(std::lround(d.radius)) : "?";
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<PortalModelRow> portal_model_rows(const fmt::PortalStart& s, const PortalModelOptions& o) {
    std::vector<PortalModelRow> out;
    const std::string f = lower(o.filter);
    for (size_t i = 0; i < s.models.size(); ++i) {
        const fmt::PortalModel& pm = s.models[i];
        PortalModelRow r;
        r.kind = o.kind_of ? o.kind_of(pm.file_id) : std::string();
        if (!o.kind.empty()) {
            const bool main = r.kind == "static" || r.kind == "animated" || r.kind == "skeleton";
            if (o.kind == "other" ? main : r.kind != o.kind) continue;
        }
        r.model = static_cast<int>(i);
        r.file_id = pm.file_id;
        r.id = pm.file_id ? std::to_string(pm.file_id) : "none";
        if (pm.file_id && o.name) r.name = o.name(pm.file_id);
        if (!contains(r.id, f) && !contains(r.kind, f) && !contains(r.name, f)) continue;
        r.flags = pm.flags ? std::to_string(pm.flags) : std::string();
        r.type = pm.type ? std::to_string(pm.type) : std::string();
        r.permutation = pm.permutation ? hex(pm.permutation) : std::string();
        r.link = pm.file_id && (!o.present || o.present(pm.file_id));
        out.push_back(std::move(r));
    }
    return out;
}

// ------------------------------------------------------------------- XML --

namespace {

/// The XML text, as UTF-16 (the text viewer) or straight as UTF-8 (Save XML, so the
/// file is never held twice). At most max_ units of either; @p stop ends it early.
class Xml {
public:
    Xml(size_t max, bool utf8, const std::atomic<bool>* stop) : max_(max), utf8_(utf8), stop_(stop) {}
    bool full() const { return cut_ || stopped_; }
    bool stopped() const { return stopped_; }
    bool cut() const { return cut_; }
    void raw(const std::wstring& s) {
        if (full()) return;
        if (stop_ && stop_->load(std::memory_order_relaxed)) {
            stopped_ = true;
            return;
        }
        if (!utf8_) {
            if (out_.size() + s.size() > max_) {
                cut_ = true;
                return;
            }
            out_ += s;
            return;
        }
        const size_t at = out8_.size();
        for (size_t i = 0; i < s.size(); ++i) {
            uint32_t c = s[i];
            if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000)
                c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint32_t>(s[++i]) - 0xDC00);
            else if (c >= 0xD800 && c < 0xE000)
                c = 0xFFFD;   // a lone surrogate
            if (c < 0x80) {
                out8_.push_back(static_cast<char>(c));
            } else if (c < 0x800) {
                out8_.push_back(static_cast<char>(0xC0 | (c >> 6)));
                out8_.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            } else if (c < 0x10000) {
                out8_.push_back(static_cast<char>(0xE0 | (c >> 12)));
                out8_.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out8_.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            } else {
                out8_.push_back(static_cast<char>(0xF0 | (c >> 18)));
                out8_.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
                out8_.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
                out8_.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            }
        }
        if (out8_.size() > max_) {
            out8_.resize(at);   // whole lines only
            cut_ = true;
        }
    }
    void line(int depth, const std::wstring& s) {
        raw(std::wstring(static_cast<size_t>(depth) * 2, L' ') + s + L"\n");
    }
    static std::wstring esc(const std::wstring& s) {
        std::wstring o;
        o.reserve(s.size());
        for (wchar_t c : s) {
            switch (c) {
            case L'<': o += L"&lt;"; break;
            case L'>': o += L"&gt;"; break;
            case L'&': o += L"&amp;"; break;
            case L'"': o += L"&quot;"; break;
            default:
                if (c < 0x20 && c != L'\t' && c != L'\n' && c != L'\r') {
                    wchar_t b[12];
                    std::swprintf(b, 12, L"&#x%x;", static_cast<unsigned>(c));
                    o += b;
                } else {
                    o.push_back(c);
                }
            }
        }
        return o;
    }
    static std::wstring esc(const std::string& utf8) {
        std::wstring w;
        // The strings Castlemist reads are UTF-8; ASCII is by far the most of them.
        for (size_t i = 0; i < utf8.size();) {
            const unsigned char c = static_cast<unsigned char>(utf8[i]);
            uint32_t cp = c;
            size_t n = 1;
            if (c >= 0xF0 && i + 3 < utf8.size()) cp = ((c & 7u) << 18) | ((utf8[i + 1] & 0x3Fu) << 12) | ((utf8[i + 2] & 0x3Fu) << 6) | (utf8[i + 3] & 0x3Fu), n = 4;
            else if (c >= 0xE0 && i + 2 < utf8.size()) cp = ((c & 15u) << 12) | ((utf8[i + 1] & 0x3Fu) << 6) | (utf8[i + 2] & 0x3Fu), n = 3;
            else if (c >= 0xC0 && i + 1 < utf8.size()) cp = ((c & 31u) << 6) | (utf8[i + 1] & 0x3Fu), n = 2;
            if (cp >= 0x10000) {
                cp -= 0x10000;
                w.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
                w.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
            } else {
                w.push_back(static_cast<wchar_t>(cp));
            }
            i += n;
        }
        return esc(w);
    }
    std::wstring take() {
        if (cut_) out_ += L"<!-- The rest is left out: the text reached its limit of " + std::to_wstring(max_) + L" characters. -->\n";
        return std::move(out_);
    }
    std::string take_utf8() { return std::move(out8_); }

private:
    std::wstring out_;
    std::string out8_;
    size_t max_;
    bool utf8_;
    const std::atomic<bool>* stop_;
    bool cut_ = false, stopped_ = false;
};

std::wstring attr(const wchar_t* name, uint64_t v) { return std::wstring(L" ") + name + L"=\"" + std::to_wstring(v) + L"\""; }
std::wstring attr(const wchar_t* name, const std::wstring& v) { return std::wstring(L" ") + name + L"=\"" + Xml::esc(v) + L"\""; }
std::wstring opt(const wchar_t* name, const std::optional<uint32_t>& v) { return v ? attr(name, *v) : std::wstring(); }
std::wstring index_attr(const wchar_t* name, uint32_t v) {
    return v == 0xFFFFFFFFu ? std::wstring(L" ") + name + L"=\"none\"" : attr(name, v);
}
std::wstring type_name(uint32_t type) {
    const std::string label = castlemist::cschema::content_type_label(type);
    return std::wstring(label.begin(), label.end());   // ASCII
}

} // namespace

namespace {

/// Writes the pack into @p x; false when @p bytes is not a cntc pack.
bool write_content_xml(Xml& x, const std::vector<uint8_t>& bytes, const std::vector<::ContentObject>& objects,
                       uint32_t file_id) {
    namespace cs = castlemist::cschema;
    const auto pack = cs::parse_content_pack(bytes);
    if (!pack) return false;
    x.line(0, L"<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
    x.line(0, L"<!-- Content database pack (cntc), written by Castlemist. Table names follow content_schema.h;"
              L" an object's strings and assets are those the content browser shows. -->");
    x.line(0, L"<contentPack" + attr(L"fileId", file_id) + attr(L"objects", pack->index_entries.size()) +
                  attr(L"contentBytes", pack->content.size()) + L">");
    const auto& types = pack->metadata.type_infos;
    if (types) {
        x.line(1, L"<typeInfos" + attr(L"count", types->size()) + L">");
        for (size_t i = 0; i < types->size() && !x.full(); ++i) {
            const cs::ContentTypeInfo& t = (*types)[i];
            x.line(2, L"<type" + attr(L"index", i) + attr(L"name", type_name(static_cast<uint32_t>(i))) +
                          opt(L"guidOffset", t.guid_offset) + opt(L"uidOffset", t.uid_offset) + opt(L"dataIdOffset", t.data_id_offset) +
                          opt(L"nameOffset", t.name_offset) + attr(L"trackReferences", t.track_references ? 1 : 0) + L"/>");
        }
        x.line(1, L"</typeInfos>");
    }
    const auto& spaces = pack->metadata.namespaces;
    if (spaces) {
        x.line(1, L"<namespaces" + attr(L"count", spaces->size()) + L">");
        for (size_t i = 0; i < spaces->size() && !x.full(); ++i) {
            const cs::ContentNamespace& n = (*spaces)[i];
            const std::wstring name(n.name_code.begin(), n.name_code.end());
            x.line(2, L"<namespace" + attr(L"index", i) + attr(L"name", name) + attr(L"domain", n.domain) +
                          (n.parent_index ? attr(L"parent", *n.parent_index) : std::wstring(L" parent=\"none\"")) + L"/>");
        }
        x.line(1, L"</namespaces>");
    }
    x.line(1, L"<fileRefs" + attr(L"count", pack->file_refs.size()) + L">");
    for (size_t i = 0; i < pack->file_refs.size() && !x.full(); ++i)
        x.line(2, L"<fileRef" + attr(L"index", i) + attr(L"fileId", pack->file_refs[i]) + L"/>");
    x.line(1, L"</fileRefs>");
    x.line(1, L"<indexEntries" + attr(L"count", pack->index_entries.size()) + L">");
    for (size_t i = 0; i < pack->index_entries.size() && !x.full(); ++i) {
        const cs::IndexEntry& e = pack->index_entries[i];
        x.line(2, L"<entry" + attr(L"index", i) + attr(L"type", e.type) + attr(L"typeName", type_name(e.type)) +
                      attr(L"offset", e.offset) + index_attr(L"namespaceIndex", e.namespace_index) +
                      index_attr(L"rootIndex", e.root_index) + L"/>");
    }
    x.line(1, L"</indexEntries>");
    x.line(1, L"<externalOffsets" + attr(L"count", pack->external_offsets.size()) + L">");
    for (size_t i = 0; i < pack->external_offsets.size() && !x.full(); ++i)
        x.line(2, L"<fixup" + attr(L"relocOffset", pack->external_offsets[i].reloc_offset) +
                      attr(L"targetFileIndex", pack->external_offsets[i].target_file_index) + L"/>");
    x.line(1, L"</externalOffsets>");
    x.line(1, L"<fileIndices" + attr(L"count", pack->file_indices.size()) + L">");
    for (size_t i = 0; i < pack->file_indices.size() && !x.full(); ++i)
        x.line(2, L"<fixup" + attr(L"relocOffset", pack->file_indices[i].reloc_offset) + L"/>");
    x.line(1, L"</fileIndices>");
    x.line(1, L"<strings" + attr(L"count", pack->strings.size()) + L">");
    for (size_t i = 0; i < pack->strings.size() && !x.full(); ++i)
        x.line(2, L"<string" + attr(L"index", i) + L">" + Xml::esc(pack->strings[i]) + L"</string>");
    x.line(1, L"</strings>");
    x.line(1, L"<objects" + attr(L"count", objects.size()) + L">");
    for (const ::ContentObject& o : objects) {
        if (x.full()) break;
        std::wstring head = L"<object" + attr(L"type", o.type) + attr(L"typeName", type_name(o.type)) +
                            attr(L"uid", o.id) + attr(L"dataId", o.data_id);
        if (!o.name.empty()) head += L" name=\"" + Xml::esc(o.name) + L"\"";
        else if (!o.owner_name.empty()) head += L" partOf=\"" + Xml::esc(o.owner_name) + L"\"";
        if (o.labels.empty() && o.assets.empty()) {
            x.line(2, head + L"/>");
            continue;
        }
        x.line(2, head + L">");
        for (const std::string& l : o.labels) x.line(3, L"<label>" + Xml::esc(l) + L"</label>");
        for (uint32_t a : o.assets) x.line(3, L"<asset" + attr(L"fileId", a) + L"/>");
        x.line(2, L"</object>");
    }
    x.line(1, L"</objects>");
    x.line(0, L"</contentPack>");
    return true;
}

} // namespace

std::wstring content_xml(const std::vector<uint8_t>& bytes, const std::vector<::ContentObject>& objects, uint32_t file_id,
                         size_t max_chars) {
    Xml x(max_chars, false, nullptr);
    return write_content_xml(x, bytes, objects, file_id) ? x.take() : std::wstring();
}

ContentXmlFile content_xml_utf8(const std::vector<uint8_t>& bytes, const std::vector<::ContentObject>& objects,
                                uint32_t file_id, size_t max_bytes, const std::atomic<bool>* stop) {
    ContentXmlFile f;
    Xml x(max_bytes, true, stop);
    f.ok = write_content_xml(x, bytes, objects, file_id);
    f.cut = x.cut();
    f.stopped = x.stopped();
    if (f.ok && !f.cut && !f.stopped) f.utf8 = x.take_utf8();
    return f;
}

} // namespace castlemist::ui::shell
