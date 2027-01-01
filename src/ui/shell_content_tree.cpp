/// @file
/// @brief The object tree's filters, rows and detail (castlemist/ui/shell_content_tree.h):
///        pure, no archive, no Slint.

#include "castlemist/ui/shell_content_tree.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string_view>

#include "castlemist/format/content_fields.h"
#include "castlemist/ui/shell_portal.h"

namespace castlemist::ui::shell {
namespace {

namespace cs = castlemist::cschema;
constexpr uint32_t kNone = ContentObjectStore::kNone;
constexpr size_t kStopEvery = 1 << 16;
constexpr uint32_t kSkillFactType = 377;
constexpr size_t kOpenAllLimit = 2000;   ///< a narrowed view with more rows starts closed

/// Lower case, no spaces around, no line breaks (they part the names in the search text).
std::string clean(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (static_cast<unsigned char>(c) < 0x20) c = ' ';
        out += c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
    }
    const size_t a = out.find_first_not_of(' ');
    if (a == std::string::npos) return {};
    return out.substr(a, out.find_last_not_of(' ') - a + 1);
}

std::string number(size_t n) { return portal_number(static_cast<int64_t>(n)); }

/// The type a filter names by number: "106", "type 106".
bool type_number(std::string_view text, uint64_t& out) {
    if (text.rfind("type ", 0) == 0) text.remove_prefix(5);
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string_view::npos) return false;
    out = std::stoull(std::string(text));
    return true;
}

std::string arrows(std::string_view path) {
    std::string out;
    for (const char c : path) {
        if (c == '.') out += " > ";
        else out += c;
    }
    return out;
}

} // namespace

// -------------------------------------------------------------- filter --

bool TreeFilter::narrowed() const { return !clean(type).empty() || !clean(name).empty() || !files.empty(); }

std::shared_ptr<const TreeView> filter_content_tree(const ContentObjectStore& s, const TreeFilter& filter,
                                                    const std::function<bool()>& stop) {
    const auto t0 = std::chrono::steady_clock::now();
    const auto stopped = [&] { return stop && stop(); };
    if (stopped()) return nullptr;
    auto v = std::make_shared<TreeView>();
    v->filter = filter;
    const size_t n = s.size();
    // Each filter takes away; what is left passed them all.
    v->state.assign(n, TreeView::kHit);
    std::vector<uint8_t>& state = v->state;

    if (const std::string type = clean(filter.type); !type.empty()) {
        uint64_t want = 0;
        const bool by_number = type_number(type, want);
        std::vector<uint32_t> types;
        for (const uint32_t t : s.types())
            if (by_number) {
                if (t == want) types.push_back(t);
            } else if (const char* known = cs::known_content_type_name(t); known && clean(known).find(type) != std::string::npos) {
                types.push_back(t);   // not "Type 106": "ty" would match every type without a name
            }
        v->types = types.size();
        // Neighbours often share a type, so the last answer is kept.
        uint32_t last = kNone;
        bool ok = false;
        for (uint32_t i = 0; i < n; ++i) {
            if (i % kStopEvery == 0 && stopped()) return nullptr;
            if (const uint32_t t = s.type(i); t != last || i == 0) {
                last = t;
                ok = std::binary_search(types.begin(), types.end(), t);
            }
            if (!ok) state[i] = 0;
        }
    }
    if (const std::string name = clean(filter.name); !name.empty()) {
        std::vector<uint8_t> named(n, 0);
        const std::string_view all = s.lower_names();
        size_t found = 0;
        for (size_t at = all.find(name); at != std::string_view::npos;) {
            if (++found % 4096 == 0 && stopped()) return nullptr;
            const uint32_t i = s.object_at(at);
            named[i] = 1;
            at = i + 1 < n ? all.find(name, s.name_start(i + 1)) : std::string_view::npos;
        }
        // A folder's name brings all that is in it.
        std::vector<uint8_t> in_named(s.folder_count(), 0);
        for (const uint32_t f : s.folders_top_down()) {
            const auto& folder = s.folder(f);
            in_named[f] = (folder.parent != kNone && in_named[folder.parent]) ||
                          clean(std::string(folder.name)).find(name) != std::string::npos;
        }
        for (uint32_t i = 0; i < n; ++i) state[i] &= named[i] | in_named[s.folder_of(i)];
    }
    if (!filter.files.empty()) {
        std::vector<uint8_t> uses(n, 0);
        for (const uint32_t file : filter.files)
            for (const uint32_t i : s.users_of(file)) uses[i] = 1;
        for (uint32_t i = 0; i < n; ++i) state[i] &= uses[i];
    }
    if (filter.show != TreeShow::All)
        for (uint32_t i = 0; i < n; ++i)
            if (!(filter.show == TreeShow::NamedObjects ? s.name_proven(i) : s.folder(s.folder_of(i)).path_proven)) state[i] = 0;
    if (stopped()) return nullptr;

    v->folder_count.assign(s.folder_count(), 0);
    for (uint32_t i = 0; i < n; ++i) {
        if (!(state[i] & TreeView::kHit)) continue;
        ++v->hits;
        const uint32_t top = s.top(i);
        uint8_t& at = state[top == kNone ? i : top];
        if (at & TreeView::kShown) continue;
        at |= TreeView::kShown;
        ++v->shown;
        ++v->folder_count[s.folder_of(i)];
    }
    const auto folders = s.folders_top_down();
    for (size_t k = folders.size(); k-- > 0;)
        if (const uint32_t parent = s.folder(folders[k]).parent; parent != kNone)
            v->folder_count[parent] += v->folder_count[folders[k]];
    v->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return v;
}

// ---------------------------------------------------------------- rows --

void ContentTreeRows::clear() {
    store_.reset();
    view_.reset();
    rows_ = {};
    open_ = {};
    filter_open_ = {};
    turned_.clear();
}

std::vector<uint8_t>& ContentTreeRows::open_folders() { return view_->filter.narrowed() ? filter_open_ : open_; }

void ContentTreeRows::show(std::shared_ptr<const ContentObjectStore> store, std::shared_ptr<const TreeView> view) {
    if (!store || !view) return clear();
    if (store != store_) {
        clear();
        open_.assign(store->folder_count(), 0);
        // The archive has one top folder (Gw2): open, so the first look shows something.
        if (const auto roots = store->root_folders(); !roots.empty()) open_[roots.front()] = 1;
    }
    store_ = std::move(store);
    view_ = std::move(view);
    turned_.clear();
    if (view_->filter.narrowed()) {
        if (view_->shown <= kOpenAllLimit) filter_open_.assign(store_->folder_count(), 1);
        else filter_open_ = open_;
    }
    rebuild();
}

bool ContentTreeRows::has_shown_part(uint32_t object) const {
    const auto parts = store_->parts(object);
    return std::any_of(parts.begin(), parts.end(), [&](uint32_t p) { return view_->part_shown(*store_, p); });
}

bool ContentTreeRows::can_open(const TreeRow& r) const {
    return r.kind == TreeRow::Folder || (r.kind == TreeRow::Object && has_shown_part(r.id));
}

bool ContentTreeRows::is_open(const TreeRow& r) const {
    if (r.kind == TreeRow::Folder) return (view_->filter.narrowed() ? filter_open_ : open_)[r.id] != 0;
    return r.kind == TreeRow::Object && open_by_default(r.id) != (turned_.count(r.id) != 0) && has_shown_part(r.id);
}

void ContentTreeRows::add_folder(uint32_t folder, uint16_t depth) {
    if (view_->folder_count[folder] == 0) return;
    rows_.push_back({folder, depth, TreeRow::Folder});
    if (!open_folders()[folder]) return;
    const auto in = static_cast<uint16_t>(depth + 1);
    for (const uint32_t c : store_->child_folders(folder)) add_folder(c, in);  // 64 deep at most
    for (const uint32_t o : store_->folder_objects(folder)) {
        if (!(view_->state[o] & TreeView::kShown)) continue;
        rows_.push_back({o, in, TreeRow::Object});
        if (open_by_default(o) == (turned_.count(o) != 0)) continue;
        for (const uint32_t p : store_->parts(o))
            if (view_->part_shown(*store_, p)) rows_.push_back({p, static_cast<uint16_t>(in + 1), TreeRow::Part});
    }
}

void ContentTreeRows::rebuild() {
    rows_.clear();
    for (const uint32_t f : store_->root_folders()) add_folder(f, 0);
}

void ContentTreeRows::toggle(size_t row) {
    if (row >= rows_.size() || !can_open(rows_[row])) return;
    const TreeRow r = rows_[row];
    if (r.kind == TreeRow::Folder) open_folders()[r.id] ^= 1;
    else if (!turned_.erase(r.id)) turned_.insert(r.id);
    rebuild();
}

int ContentTreeRows::row_of(TreeRow::Kind kind, uint32_t id) const {
    for (size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].id == id && rows_[i].kind == kind) return static_cast<int>(i);
    return -1;
}

int ContentTreeRows::reveal(TreeRow::Kind kind, uint32_t id) {
    if (!store_ || !view_) return -1;
    uint32_t folder = kNone;
    if (kind == TreeRow::Folder) {
        if (id >= store_->folder_count() || view_->folder_count[id] == 0) return -1;
        folder = store_->folder(id).parent;
    } else {
        if (id >= store_->size()) return -1;
        const uint32_t top = store_->top(id);
        kind = top == kNone ? TreeRow::Object : TreeRow::Part;
        if (!(view_->state[top == kNone ? id : top] & TreeView::kShown)) return -1;
        if (top != kNone) {
            if (!view_->part_shown(*store_, id)) return -1;
            if (!is_open({top, 0, TreeRow::Object}) && !turned_.erase(top)) turned_.insert(top);
        }
        folder = store_->folder_of(id);
    }
    for (; folder != kNone; folder = store_->folder(folder).parent) open_folders()[folder] = 1;
    rebuild();
    return row_of(kind, id);
}

int ContentTreeRows::key(TreeKey k, int row, int page) {
    const int last = static_cast<int>(rows_.size()) - 1;
    if (last < 0) return -1;
    if (row < 0 || row > last) return 0;
    const TreeRow r = rows_[static_cast<size_t>(row)];
    switch (k) {
    case TreeKey::Up: return std::max(0, row - 1);
    case TreeKey::Down: return std::min(last, row + 1);
    case TreeKey::PageUp: return std::max(0, row - std::max(1, page));
    case TreeKey::PageDown: return std::min(last, row + std::max(1, page));
    case TreeKey::Home: return 0;
    case TreeKey::End: return last;
    case TreeKey::Right:
        if (!can_open(r)) return row;
        if (is_open(r)) return std::min(last, row + 1);
        toggle(static_cast<size_t>(row));
        return row;
    case TreeKey::Left:
        if (can_open(r) && is_open(r)) {
            toggle(static_cast<size_t>(row));
            return row;
        }
        for (int i = row - 1; i >= 0; --i)
            if (rows_[static_cast<size_t>(i)].depth < r.depth) return i;
        return row;
    }
    return row;
}

TreeRowText content_tree_row_text(const ContentObjectStore& s, const TreeView& view, const TreeRow& row) {
    TreeRowText t;
    if (row.kind == TreeRow::Folder) {
        const auto& f = s.folder(row.id);
        t.name = f.name;
        t.proven = f.name_proven;
        t.count = number(view.folder_count[row.id]);
        return t;
    }
    const auto label = s.label(row.id);
    t.type = cs::content_type_text(label.type);
    t.name = label.name.empty() ? "no name" : label.name;
    t.proven = label.name_proven;
    t.dim = row.kind == TreeRow::Object && !(view.state[row.id] & TreeView::kHit);
    return t;
}

std::string content_tree_summary(const ContentObjectStore& s, const TreeView& v) {
    if (v.hits == s.size())
        return number(s.size()) + " objects \xC2\xB7 " + number(s.part_count()) + " of them parts of another";
    return number(v.hits) + " of " + number(s.size()) + " objects";
}

std::string content_tree_empty_note(const TreeView& v) {
    if (v.shown) return {};
    if (!clean(v.filter.type).empty() && v.types == 0)
        return "No type is called \"" + v.filter.type + "\". Try a word like Skill, or a number like 106.";
    if (v.filter.show != TreeShow::All) return "Nothing matches. Pick All to see objects without a known name too.";
    if (!v.filter.files.empty() && clean(v.filter.type).empty() && clean(v.filter.name).empty()) return "No object uses this file.";
    return "Nothing matches.";
}

// -------------------------------------------------------------- detail --

std::vector<TreeField> content_tree_fields(const ContentObjectStore& s, uint32_t object, const TreePacks& packs,
                                           castlemist::cmap::GameTexts& texts) {
    namespace cntc = castlemist::cntc;
    std::vector<TreeField> out;
    if (object >= s.size()) return out;
    const castlemist::cschema::ContentObjectId id = s.id(object);
    const auto pack = packs(id.pack_file_id);
    const cntc::Object* o = pack ? pack->object_at(id.offset) : nullptr;
    if (!o) return out;

    const auto target = [&](const cntc::Ref& r) {   // a pack's number counts from the root pack
        const uint32_t file = r.external ? cs::CONTENT_ROOT_FILE_ID + r.target_file_index : id.pack_file_id;
        return s.find({file, r.target_offset});
    };
    // A link's type is in the store. Only what a tooltip's words are in is read from its pack.
    std::vector<std::shared_ptr<const cntc::Pack>> open;
    cntc::Object known;
    const cntc::Pack nothing;
    const auto there = [&](const cntc::Ref& r) -> std::pair<const cntc::Pack*, const cntc::Object*> {
        const uint32_t t = target(r);
        if (t == kNone) return {};
        if (s.type(t) == kSkillFactType) {
            const auto at = s.id(t);
            if (auto p = packs(at.pack_file_id)) {
                open.push_back(p);
                if (const cntc::Object* found = p->object_at(at.offset)) return {p.get(), found};
            }
        }
        known.type = s.type(t);
        return {&nothing, &known};
    };
    const auto names = castlemist::cmap::text_names();
    for (const cs::ContentFieldValue& f : cs::read_content_fields(*pack, *o, there).rows) {
        using Kind = cs::ContentFieldValue::Kind;
        if (out.size() == kTreeFieldsShown) {
            out.push_back({"", "The rest is in the game content viewer.", {}});
            break;
        }
        if (f.kind == Kind::Head) {
            out.push_back({"", f.label, {}});
            continue;
        }
        TreeField row{f.label == "Name" ? "Name in the game" : f.label, f.value, {}};
        if (f.label_text)
            if (std::string label = texts.read(f.label_text).text; !label.empty()) row.label = std::move(label);
        if (!f.proven) row.label += " (?)";
        if (f.kind == Kind::Text) {
            const castlemist::cmap::GameText t = texts.read(f.text);
            if (t.text.empty() && !t.locked) continue;
            row.value = t.locked ? "Locked" : t.text;
        } else if (f.kind == Kind::Link) {
            const uint32_t t = target(f.link);
            if (t == kNone) continue;
            const std::optional<uint32_t> data = s.data_id(t);
            const std::string& name = names->name(s.type(t), data.value_or(0));
            const auto label = s.label(t);
            row.value = cs::content_type_text(label.type) + " " + (name.empty() || !data ? label.name : name);
            row.link = {TreeLink::Object, t};
        }
        if (!f.note.empty()) row.value += (row.value.empty() ? "" : " · ") + f.note;
        out.push_back(std::move(row));
    }
    return out;
}

std::string content_object_id_text(const cs::ContentObjectId& id) {
    char b[40];
    std::snprintf(b, sizeof b, "%u:0x%x", id.pack_file_id, id.offset);
    return b;
}

TreeDetail content_tree_detail(const ContentObjectStore& s, const TreeRow& row,
                               const std::function<std::string(uint32_t, uint32_t)>& game_name) {
    TreeDetail d;
    const auto add = [&](const char* label, std::string value, TreeLink link = {}) {
        d.fields.push_back({label, std::move(value), link});
    };
    const auto folder_field = [&](uint32_t folder) {
        add("Folder", arrows(s.folder_path(folder)), {TreeLink::Folder, folder});
        if (!s.folder(folder).path_proven) add("", "A part that starts with ~ is a code. Its real name is not known.");
    };
    if (row.id == kNone) return d;
    if (row.kind == TreeRow::Folder) {
        if (row.id >= s.folder_count()) return d;
        const auto& f = s.folder(row.id);
        d.type = "Folder";
        d.name = f.name;
        d.proven = f.name_proven;
        folder_field(row.id);
        add("Folders right in it", number(f.child_count));
        add("Objects right in it", number(f.object_count));
        return d;
    }
    if (row.id >= s.size()) return d;
    const auto label = s.label(row.id);
    const std::string code = s.name_code(row.id);
    d.type = cs::content_type_label(label.type);
    d.name = label.name.empty() ? "no name" : label.name;
    d.proven = label.name_proven;
    const cs::ContentTypeName* type = cs::find_content_type_name(label.type);
    add("Type", !type          ? d.type + " (what it is called is not known)"
                : type->proven ? d.type + " (type " + std::to_string(label.type) + ")"
                               : d.type + " (type " + std::to_string(label.type) + "; this name is our best guess)");
    folder_field(s.folder_of(row.id));
    if (label.name_proven) add("Name", label.name + " (known: it gives the code " + code + " that the game stores)");
    else if (!code.empty()) add("Name", "Not known. The game stores only the code " + code + ".");
    else add("Name", "The game stores no name for it.");
    if (const auto id = s.data_id(row.id)) {
        if (const std::string shown = game_name ? game_name(label.type, *id) : std::string(); !shown.empty())
            add("Shown in game as", shown);
        add("Game id", std::to_string(*id));
    }
    if (const auto uid = s.uid(row.id)) add("Inner id", std::to_string(*uid));
    add("Object id", content_object_id_text(s.id(row.id)));
    const uint32_t pack = s.id(row.id).pack_file_id;
    add("Pack", "File " + std::to_string(pack));   // no link: a pack opens as this same tree
    const auto short_name = [&](uint32_t o) {
        const auto l = s.label(o);
        return cs::content_type_label(l.type) + (l.name.empty() ? std::string() : " " + l.name);
    };
    const uint32_t top = s.top(row.id);
    if (top != kNone) add("Part of", short_name(top), {TreeLink::Object, top});
    for (const uint32_t f : s.files(row.id)) d.files.push_back({f, {}});
    if (top == kNone) {
        const auto parts = s.parts(row.id);
        if (!parts.empty()) add("Parts", number(parts.size()));
        std::unordered_set<uint32_t> listed;
        for (const TreeFile& f : d.files) listed.insert(f.file_id);
        for (const uint32_t p : parts)
            for (const uint32_t f : s.files(p))
                if (listed.insert(f).second) d.files.push_back({f, "in its part " + short_name(p)});
    }
    return d;
}

} // namespace castlemist::ui::shell
