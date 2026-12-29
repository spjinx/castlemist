/// @file
/// @brief The Game Content viewer's lists, field rows and history
///        (castlemist/ui/shell_content.h): pure, no archive, no Slint.

#include "castlemist/ui/shell_content.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#include "castlemist/extract/content_types.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/portal_manifest.h"
#include "castlemist/ui/shell_portal.h"

namespace castlemist::ui::shell {
namespace {

namespace cs = castlemist::cschema;
namespace cntc = castlemist::cntc;
namespace cmap = castlemist::cmap;

constexpr uint32_t kTypeOffset = 16;
constexpr uint32_t kMapNameField = 176;
constexpr size_t kMaxFolderDepth = 32;   // a parent row is not checked for cycles (content_schema.h)

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
std::string lower(std::string s) {
    for (char& c : s) c = lower(c);
    return s;
}
bool contains(const std::string& hay, const std::string& needle_lower) {
    return std::search(hay.begin(), hay.end(), needle_lower.begin(), needle_lower.end(),
                       [](char a, char b) { return lower(a) == b; }) != hay.end();
}
std::string number(uint64_t v) { return portal_number(static_cast<int64_t>(v)); }
std::string plural(size_t n, const char* one, const char* many) { return number(n) + " " + (n == 1 ? one : many); }

const std::string* string_at(const cntc::Object& o, uint32_t field) {
    for (const auto& [f, s] : o.strings)
        if (f == field) return &s;
    return nullptr;
}

/// The type's row of the type table, or null.
const cs::ContentTypeInfo* type_info(const ContentDb& db, uint32_t type) {
    return type < db.types.size() ? &db.types[type] : nullptr;
}

} // namespace

// -------------------------------------------------------------- database --

int ContentDb::pack_of_base(uint32_t base_id) const {
    for (size_t i = 0; i < packs.size(); ++i)
        if (packs[i] && packs[i]->base_id == base_id) return static_cast<int>(i);
    return -1;
}

const cntc::Pack* ContentDb::pack(int i) const {
    return i >= 0 && static_cast<size_t>(i) < packs.size() ? packs[static_cast<size_t>(i)].get() : nullptr;
}

const cntc::Object* ContentDb::object(const ContentKey& k) const {
    const cntc::Pack* p = pack(k.pack);
    return p ? p->object_at(k.begin) : nullptr;
}

uint32_t ContentDb::file_of(uint32_t i) const {
    if (!files_known()) return 0;
    const auto& refs = packs[anchor]->file_refs;
    return i < refs.size() ? refs[i] : 0;
}

ContentTarget content_target(const ContentDb& db, const ContentKey& from, const cntc::Ref& r) {
    ContentTarget t;
    size_t pack = static_cast<size_t>(from.pack);
    if (r.external) {
        // Counted from the pack with the fileRefs table, in file id order: only right when
        // no pack is missing from the list.
        if (!db.all_listed) return t;
        if (!db.files_known()) {
            t.state = db.complete ? ContentTarget::State::Missing : ContentTarget::State::Waiting;
            return t;
        }
        if (r.target_file_index >= db.packs.size() - db.anchor) return t;
        pack = db.anchor + r.target_file_index;
    }
    if (pack >= db.packs.size()) return t;
    if (pack < db.states.size() && db.states[pack] == ContentDb::State::Waiting) {
        t.state = ContentTarget::State::Waiting;
        return t;
    }
    const auto& objs = db.packs[pack]->objects;
    auto it = std::upper_bound(objs.begin(), objs.end(), r.target_offset,
                               [](uint32_t v, const cntc::Object& o) { return v < o.begin; });
    if (it == objs.begin()) return t;
    --it;
    if (r.target_offset >= it->end) return t;
    t.key = {static_cast<int>(pack), it->begin};
    t.inside = r.target_offset - it->begin;
    t.state = t.inside ? ContentTarget::State::Inside : ContentTarget::State::Object;
    return t;
}

// ----------------------------------------------------------------- names --

ContentTypeName content_type_label(uint32_t type) {
    // Names this project measured (docs/research/gw2-skill-effects.md,
    // gw2-armor-skins-and-dyes.md, format/content_map.h, npc/catalogue.cpp).
    switch (type) {
    case 9: return {"Color", true, true};
    case 65: return {"Skill Bar", true, true};
    case 67: return {"Character", true, true};
    case 147: return {"Color Palette", true, true};
    case 183: return {"Effect", true, true};
    case 240: return {"Container Contents", true, true};
    case 302: return {"Mount Skin", true, true};
    case 377: return {"Skill Fact", true, true};
    default: break;
    }
    if (const char* s = content_type_name(type)) {
        // This one comes from another tool's list; no check of ours backs it.
        const bool proven = type != 12;
        return {s, true, proven};
    }
    return {"Type " + std::to_string(type), false, false};
}

std::string content_code_name(const cntc::Object& o) {
    return o.name_from_owner ? std::string() : o.code_name;
}

ContentId content_id(const ContentDb& db, const ContentKey& k) {
    ContentId id;
    const cntc::Object* o = db.object(k);
    if (!o) return id;
    id.api = cmap::content_kind(o->type) != nullptr;
    const cs::ContentTypeInfo* t = type_info(db, o->type);
    id.data = id.api || (t && t->data_id_offset == cs::CONTENT_DATA_ID_OFFSET);
    id.value = id.data ? o->data_id : db.pack(k.pack)->u32(*o, cs::CONTENT_UID_OFFSET);
    return id;
}

ContentTitle content_title(const ContentDb& db, const ContentKey& k, const ContentNames& names) {
    ContentTitle t;
    const cntc::Object* o = db.object(k);
    if (!o) return t;
    if (names && cmap::named_kind(o->type)) {
        const std::optional<std::string> n = names(o->type, o->data_id);
        if (n && !n->empty()) return {ContentTitle::From::Game, *n, false};
        t.pending = !n;
    }
    if (o->type == cs::CONTENT_TYPE_MAPS) {
        const std::string* s = string_at(*o, kMapNameField);
        if (s && !s->empty() && !is_content_slug(*s)) return {ContentTitle::From::Map, *s, t.pending};
    }
    t.text = content_code_name(*o);
    if (!t.text.empty()) {
        t.from = ContentTitle::From::Code;
        return t;
    }
    t.text = content_type_label(o->type).text + " #" + std::to_string(content_id(db, k).value);
    return t;
}

// ----------------------------------------------------------------- lists --

std::vector<ContentTypeRow> content_type_rows(const ContentDb& db, int pack) {
    std::unordered_map<uint32_t, size_t> counts;
    size_t total = 0;
    for (size_t i = 0; i < db.packs.size(); ++i) {
        if ((pack >= 0 && static_cast<size_t>(pack) != i) || !db.packs[i]) continue;
        for (const cntc::Object& o : db.packs[i]->objects) ++counts[o.type];
        total += db.packs[i]->objects.size();
    }
    std::vector<ContentTypeRow> out;
    for (const auto& [type, n] : counts) out.push_back({static_cast<int>(type), content_type_label(type), n});
    std::sort(out.begin(), out.end(), [](const ContentTypeRow& a, const ContentTypeRow& b) {
        if (a.name.known != b.name.known) return a.name.known;
        if (a.name.known && a.name.text != b.name.text) return a.name.text < b.name.text;
        return a.type < b.type;
    });
    out.insert(out.begin(), ContentTypeRow{-1, {"All types", true, true}, total});
    return out;
}

std::vector<ContentKey> content_objects(const ContentDb& db, const ContentQuery& q, const ContentNames& names,
                                        const std::function<bool()>& stop) {
    struct Hit {
        ContentKey key;
        uint32_t type;
        ContentId id;
        bool exact;
        std::string name;   // by_name only, lower case
        bool named;
    };
    std::vector<Hit> hits;
    std::string text = q.text;
    while (!text.empty() && text.front() == ' ') text.erase(text.begin());
    while (!text.empty() && text.back() == ' ') text.pop_back();
    text = lower(text);
    const bool digits = !text.empty() && text.size() <= 10 &&
                        std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
    size_t seen = 0;
    for (size_t i = 0; i < db.packs.size(); ++i) {
        if ((q.pack >= 0 && static_cast<size_t>(q.pack) != i) || !db.packs[i]) continue;
        const cntc::Pack& p = *db.packs[i];
        for (const cntc::Object& o : p.objects) {
            if ((++seen & 1023) == 0 && stop && stop()) return {};
            if (q.type >= 0 && o.type != static_cast<uint32_t>(q.type)) continue;
            Hit h{{static_cast<int>(i), o.begin}, o.type, {}, false, {}, false};
            h.id = content_id(db, h.key);
            const uint32_t uid = p.u32(o, cs::CONTENT_UID_OFFSET);
            std::optional<std::string> game;
            const bool can_name = names && cmap::named_kind(o.type);
            if ((q.by_name || !text.empty()) && can_name) game = names(o.type, o.data_id);
            if (!text.empty()) {
                bool match = game && contains(*game, text);
                if (digits) {
                    const std::string v = std::to_string(h.id.value), u = std::to_string(uid);
                    h.exact = v == text || u == text;
                    match = match || v.find(text) != std::string::npos || u.find(text) != std::string::npos;
                }
                // A code name in its bytes can be another object's (cntc_pack.h): only its own counts.
                match = match || contains(content_code_name(o), text);
                for (size_t s = 0; !match && s < o.strings.size(); ++s)
                    match = !is_content_slug(o.strings[s].second) && contains(o.strings[s].second, text);
                if (!match) continue;
            }
            if (q.by_name) {
                const ContentTitle t = content_title(db, h.key, [&](uint32_t, uint32_t) { return game; });
                h.named = t.from == ContentTitle::From::Game || t.from == ContentTitle::From::Map;
                h.name = lower(t.text);
            }
            hits.push_back(std::move(h));
        }
    }
    if (stop && stop()) return {};
    std::sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        if (a.exact != b.exact) return a.exact;
        if (q.by_name) {
            if (a.named != b.named) return a.named;
            if (a.name != b.name) return a.name < b.name;
        }
        if (a.type != b.type) return a.type < b.type;
        if (a.id.value != b.id.value) return a.id.value < b.id.value;
        if (a.key.pack != b.key.pack) return a.key.pack < b.key.pack;
        return a.key.begin < b.key.begin;
    });
    std::vector<ContentKey> out;
    out.reserve(hits.size());
    for (const Hit& h : hits) out.push_back(h.key);
    return out;
}

std::string content_object_note(const ContentDb& db, const ContentKey& k) {
    const cntc::Object* o = db.object(k);
    if (!o) return {};
    const ContentId id = content_id(db, k);
    std::string s = (id.data ? "ID " : "Internal ID ") + std::to_string(id.value);
    if (!o->files.empty()) s += " · " + plural(o->files.size(), "file", "files");
    if (!o->refs.empty()) s += " · " + plural(o->refs.size(), "link", "links");
    return s;
}

// ---------------------------------------------------------------- fields --

namespace {

/// A number whose place in the object, and so its meaning, is known.
struct Known {
    uint32_t field;
    const char* label;
    std::string note;
    bool proven;
};

/// "CraftingMaterial" reads "Crafting material".
std::string enum_note(const char* s) {
    if (!s) return "Not a value we know";
    std::string out;
    for (const char* c = s; *c; ++c) {
        if (c != s && *c >= 'A' && *c <= 'Z') {
            out += ' ';
            out += static_cast<char>(*c - 'A' + 'a');
        } else {
            out += *c;
        }
    }
    return out;
}

std::vector<Known> known_numbers(const cntc::Pack& p, const cntc::Object& o) {
    std::vector<Known> out;
    const uint32_t size = o.end - o.begin;
    const auto has = [&](uint32_t f) { return f + 4 <= size; };
    const auto v = [&](uint32_t f) { return p.u32(o, f); };
    if (o.type == cs::CONTENT_TYPE_ITEMS) {
        if (has(44)) out.push_back({44, "Item type", enum_note(cs::to_string(static_cast<cs::ItemType>(v(44)))), true});
        if (has(96)) out.push_back({96, "Rarity", enum_note(cs::to_string(static_cast<cs::ItemRarity>(v(96)))), true});
        if (has(116)) out.push_back({116, "Level", "", true});
        if (has(44) && v(44) == static_cast<uint32_t>(cs::ItemType::Armor)) {
            if (has(184)) out.push_back({184, "Armor slot", enum_note(cs::to_string(static_cast<cs::ArmorSlot>(v(184)))), true});
            if (has(280))
                out.push_back({280, "Armor weight", enum_note(cs::to_string(static_cast<cs::ArmorWeightClass>(v(280)))), true});
        }
    }
    if (o.type == cs::CONTENT_TYPE_SKINS && has(128)) {
        // docs/research/gw2-armor-skins-and-dyes.md: the numbers are the item types'.
        out.push_back({128, "Skin type", enum_note(cs::to_string(static_cast<cs::ItemType>(v(128)))), true});
        if (v(128) == static_cast<uint32_t>(cs::ItemType::Armor)) {
            for (const cntc::Ref& r : o.refs) {
                if (r.field != 136 || r.external || r.target_offset < o.begin || r.target_offset >= o.end) continue;
                const uint32_t look = r.target_offset - o.begin;   // the appearance block
                if (has(look + 48))
                    out.push_back({look + 48, "Armor slot", enum_note(cs::to_string(static_cast<cs::ArmorSlot>(v(look + 48)))), true});
                if (has(look + 52))
                    out.push_back({look + 52, "Armor weight",
                                   enum_note(cs::to_string(static_cast<cs::ArmorWeightClass>(v(look + 52)))), true});
            }
        }
    }
    return out;
}

/// What is known about a file slot's use. The label is about the use; what the file is
/// comes from the file itself, in the shell.
struct SlotLabel {
    std::string text;
    bool proven;
};
SlotLabel file_label(uint32_t type, uint32_t field, uint32_t variants) {
    std::string s = cs::asset_ref_label(type, field);
    if (s == "model variant" && (field - cs::kSkinVariantFileOffset) / 32 >= variants) s = "file ref";
    if (s == "file ref") return {"Field +" + std::to_string(field), true};
    std::string t = s;
    t[0] = static_cast<char>(t[0] >= 'a' && t[0] <= 'z' ? t[0] - 32 : t[0]);
    // Some maps hold a sound script in these slots, so the label is only the usual use.
    const bool proven = type != cs::CONTENT_TYPE_MAPS || field < 72 || field == 104;
    return {t, proven};
}

SlotLabel link_label(uint32_t type, uint32_t field) {
    if (type == cs::CONTENT_TYPE_ITEMS && field == 176) return {"Skin", true};
    return {"Field +" + std::to_string(field), true};
}

std::string join_folder(const ContentDb& db, uint32_t index, bool& codes) {
    std::vector<std::string> parts;
    std::optional<uint32_t> at = index;
    for (size_t n = 0; at && *at < db.folders.size() && n < kMaxFolderDepth; ++n) {
        const std::string* name = *at < db.folder_names.size() ? &db.folder_names[*at] : nullptr;
        if (name && !name->empty()) {
            parts.push_back(*name);   // the full name: the rest of the way up is in it
            break;
        }
        const std::u16string& code = db.folders[*at].name_code;
        parts.push_back(code.empty() ? "(no name)" : std::string(code.begin(), code.end()));
        codes = true;
        at = db.folders[*at].parent_index;
    }
    std::string s;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) s += (s.empty() ? "" : " > ") + *it;
    return s;
}

/// "Could be 0.25" for a number that reads as a sensible decimal and hardly as a count.
std::string decimal_note(uint32_t v) {
    float f;
    std::memcpy(&f, &v, 4);
    const float a = std::fabs(f);
    if (!std::isfinite(f) || a < 1e-4f || a > 1e6f || v < 0x10000) return {};
    char b[48];
    std::snprintf(b, sizeof b, "As a decimal number: %.6g", static_cast<double>(f));
    return b;
}

} // namespace

std::vector<ContentFieldRow> content_field_rows(const ContentDb& db, const ContentKey& k, size_t max_unknown) {
    using Row = ContentFieldRow;
    std::vector<Row> out;
    const cntc::Object* op = db.object(k);
    if (!op) return out;
    const cntc::Object& o = *op;
    const cntc::Pack& p = *db.pack(k.pack);
    const uint32_t size = o.end - o.begin;
    std::vector<bool> used(size / 4 + 2, false);
    const auto use = [&](uint32_t field, uint32_t bytes) {
        for (uint32_t f = field; f < field + bytes && f < size; f += 4) used[f / 4] = true;
    };
    /// A slot is 8 bytes, the upper half 0; anything else there stays visible.
    const auto use_slot = [&](uint32_t field) { use(field, p.u32(o, field + 4) == 0 ? 8 : 4); };
    const auto head = [&](std::string t) { out.push_back({Row::Kind::Head, std::move(t), {}, {}}); };
    const auto fact = [&](std::string l, std::string v, std::string n = {}, bool proven = true) {
        out.push_back({Row::Kind::Fact, std::move(l), std::move(v), std::move(n), proven});
    };

    // What it is.
    head("About");
    const ContentTypeName type = content_type_label(o.type);
    fact("Type", type.known ? type.text + " (" + std::to_string(o.type) + ")" : std::to_string(o.type),
         type.known ? "" : "We do not know what this type is called", !type.known || type.proven);
    use(kTypeOffset, 4);
    const cs::ContentTypeInfo* info = type_info(db, o.type);
    const ContentId id = content_id(db, k);
    if (id.data) {
        fact(id.api ? "API ID" : "Data ID", std::to_string(id.value),
             id.api ? "The game's web API uses this number" : "A number the game gives objects of this type");
        use(cs::CONTENT_DATA_ID_OFFSET, 4);
    }
    fact("Internal ID", std::to_string(p.u32(o, cs::CONTENT_UID_OFFSET)), "The game's own number for it within its type");
    use(cs::CONTENT_UID_OFFSET, 4);
    if (const cmap::ContentKind* kind = cmap::content_kind(o.type); kind && kind->chat_header)
        fact("Chat link", castlemist::chat::encode_id(kind->chat_header, o.data_id), "Paste it in the game's chat");
    if (!o.code_name.empty())
        fact("Code name", o.code_name, o.name_from_owner ? "It has no name: this is the object it is a part of"
                                                         : "A scrambled name; the game does not ship the real one");
    if (info && info->guid_offset && size >= 16 && *info->guid_offset <= size - 16) {
        castlemist::format::ContentGuid g{};
        std::memcpy(g.data(), p.content.data() + o.begin + *info->guid_offset, g.size());
        fact("GUID", castlemist::format::content_map_guid_text(g), "The same in every version of the game");
        use(*info->guid_offset, 16);
    }
    if (o.namespace_index < db.folders.size()) {
        bool codes = false;
        const std::string path = join_folder(db, o.namespace_index, codes);
        fact("Folder", path, codes ? "Five-letter parts are scrambled names" : "Where the game's makers keep it");
    }
    fact("Content file", p.file_id ? std::to_string(p.file_id) : std::string("not known"),
         number(size) + " bytes at " + number(o.begin));

    // Numbers with a known place.
    const std::vector<Known> known = known_numbers(p, o);
    if (!known.empty()) {
        head("Values");
        for (const Known& n : known) {
            fact(n.label, std::to_string(p.u32(o, n.field)), n.note, n.proven);
            use(n.field, 4);
        }
    }

    if (!o.files.empty()) {
        head("Files");
        // The main model and the icon first, then in place order.
        std::vector<std::pair<uint32_t, uint32_t>> files(o.files.begin(), o.files.end());
        const auto rank = [&](uint32_t field) {
            const std::string_view s = cs::asset_ref_label(o.type, field);
            return s == "model" ? 0 : s == "icon" ? 1 : 2;
        };
        std::stable_sort(files.begin(), files.end(), [&](const auto& a, const auto& b) { return rank(a.first) < rank(b.first); });
        const uint32_t variants = o.type == cs::CONTENT_TYPE_SKINS ? p.u32(o, cs::kSkinVariantCountOffset) : 0;
        for (const auto& [field, index] : files) {
            const SlotLabel l = file_label(o.type, field, variants);
            Row r{Row::Kind::File, l.text};
            r.proven = l.proven;
            r.file_id = db.file_of(index);
            if (r.file_id) {
                r.value = std::to_string(r.file_id);
                r.link = true;
            } else if (!db.files_known()) {
                r.value = "…";
                r.note = db.complete ? "The list of files did not read" : "The list of files is still being read";
            } else {
                r.value = "None";
            }
            use_slot(field);
            out.push_back(std::move(r));
        }
    }

    // Pointers into the object itself (its own lists and blocks) are layout, not links.
    std::vector<Row> links;
    std::vector<std::pair<uint32_t, Row>> rest;   // {place, row}: everything not understood
    for (const cntc::Ref& ref : o.refs) {
        const ContentTarget t = content_target(db, k, ref);
        SlotLabel l = link_label(o.type, ref.field);
        if (l.text == "Skin") {   // the place is the usual one: the object there has the last word
            const cntc::Object* there = t.state == ContentTarget::State::Object ? db.object(t.key) : nullptr;
            if (!there) l.proven = false;
            else if (there->type != cs::CONTENT_TYPE_SKINS) l.text = "Field +" + std::to_string(ref.field);
        }
        Row r{Row::Kind::Object, l.text};
        r.proven = l.proven;
        use_slot(ref.field);
        if (t.state == ContentTarget::State::Inside && t.key == k) {
            r.kind = Row::Kind::Unknown;
            r.label = "+" + std::to_string(ref.field);
            r.value = "Points to +" + std::to_string(t.inside);
            r.note = "A place in this same object";
            rest.emplace_back(ref.field, std::move(r));
            continue;
        }
        switch (t.state) {
        case ContentTarget::State::Object:
        case ContentTarget::State::Inside:
            r.target = t.key;
            r.link = true;
            r.value = std::to_string(content_id(db, t.key).value);
            if (t.inside) r.note = "Points inside it, at +" + std::to_string(t.inside);
            break;
        case ContentTarget::State::Waiting:
            r.value = "…";
            r.note = "In a content file that is still being read";
            break;
        case ContentTarget::State::Missing:
            r.value = "Not found";
            r.note = ref.external && !db.all_listed ? "In another content file. Use File > Build Index DB first."
                                                    : "No object is there";
            break;
        }
        links.push_back(std::move(r));
    }
    if (!links.empty()) {
        head("Links to other objects");
        out.insert(out.end(), links.begin(), links.end());
    }

    bool text_head = false;
    for (const auto& [field, s] : o.strings) {
        use_slot(field);
        if (s.empty() || is_content_slug(s)) continue;
        if (!text_head) head("Text");
        text_head = true;
        fact(o.type == cs::CONTENT_TYPE_MAPS && field == kMapNameField ? "Map name in the files"
                                                                       : "Field +" + std::to_string(field),
             s);
    }

    // The rest, so nothing is hidden: in place order, runs of zeros as one row.
    size_t unknown = 0, left_out = 0;
    for (uint32_t f = 0; f + 4 <= size;) {
        if (used[f / 4]) {
            f += 4;
            continue;
        }
        const uint32_t v = p.u32(o, f);
        uint32_t end = f + 4;
        if (v == 0)
            while (end + 4 <= size && !used[end / 4] && p.u32(o, end) == 0) end += 4;
        if (unknown >= max_unknown) {
            left_out += (end - f) / 4;
            f = end;
            continue;
        }
        ++unknown;
        Row r{Row::Kind::Unknown, "+" + std::to_string(f)};
        if (v == 0) {
            if (end - f > 4) r.label += " to +" + std::to_string(end - 4);
            r.value = "0";
        } else {
            r.value = std::to_string(v);
            r.note = decimal_note(v);
        }
        rest.emplace_back(f, std::move(r));
        f = end;
    }
    if (!rest.empty()) {
        std::stable_sort(rest.begin(), rest.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        head("Not understood yet");
        for (auto& [f, r] : rest) out.push_back(std::move(r));
        if (left_out)
            out.push_back({Row::Kind::Unknown, "", number(left_out) + " more values", "Left out here. The Hex tab shows every byte."});
    }
    return out;
}

// --------------------------------------------------------------- history --

void ContentHistory::cut(size_t at) {
    visits_.erase(visits_.lower_bound(at), visits_.end());
    // The window went on from the step before: links undone there are gone too.
    if (at > 0)
        if (auto it = visits_.find(at - 1); it != visits_.end()) it->second.places.resize(it->second.at + 1);
}

bool ContentHistory::enter(size_t at, uint32_t base) {
    now_ = at;
    on_ = true;
    auto it = visits_.find(at);
    if (it != visits_.end() && it->second.base == base) return true;
    Visit v;
    v.base = base;
    v.places.emplace_back();
    visits_[at] = std::move(v);
    return false;
}

ContentPlace& ContentHistory::place() {
    auto it = visits_.find(now_);
    if (it == visits_.end()) return none_ = {};
    return it->second.places[it->second.at];
}

void ContentHistory::follow(ContentPlace next) {
    auto it = visits_.find(now_);
    if (it == visits_.end()) return;
    Visit& v = it->second;
    v.places.resize(v.at + 1);
    v.places.push_back(std::move(next));
    ++v.at;
}

bool ContentHistory::can_step(int by) const {
    auto it = visits_.find(now_);
    if (!on_ || it == visits_.end()) return false;
    return by < 0 ? it->second.at > 0 : it->second.at + 1 < it->second.places.size();
}

bool ContentHistory::step(int by) {
    if (!can_step(by)) return false;
    Visit& v = visits_.find(now_)->second;
    v.at = by < 0 ? v.at - 1 : v.at + 1;
    return true;
}

} // namespace castlemist::ui::shell
