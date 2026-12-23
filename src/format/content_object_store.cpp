#include "castlemist/format/content_object_store.h"

#include <algorithm>
#include <cstring>

namespace castlemist::cschema {
namespace {

constexpr uint32_t kMaxPacks = 64;
constexpr size_t kMaxTreeDepth = 64;  // as ContentObjectIndex cuts its paths
constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/// The reader only gives codes of five base64 characters.
uint32_t pack_code(std::string_view code) {
    uint32_t v = 0;
    for (const char c : code) {
        const char* at = std::strchr(kBase64, c);
        v = v * 64 + static_cast<uint32_t>(at ? at - kBase64 : 0);
    }
    return v;
}

std::string unpack_code(uint32_t v) {
    std::string s(5, 'A');
    for (size_t i = 5; i-- > 0; v /= 64) s[i] = kBase64[v % 64];
    return s;
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }
bool digit(char c) { return c >= '0' && c <= '9'; }

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = lower(c);
    return out;
}

template <class T>
size_t bytes_of(const std::vector<T>& v) {
    return v.capacity() * sizeof(T);
}

} // namespace

bool natural_less(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            const size_t i0 = i, j0 = j;
            while (i < a.size() && digit(a[i])) ++i;
            while (j < b.size() && digit(b[j])) ++j;
            std::string_view x = a.substr(i0, i - i0), y = b.substr(j0, j - j0);
            while (x.size() > 1 && x.front() == '0') x.remove_prefix(1);
            while (y.size() > 1 && y.front() == '0') y.remove_prefix(1);
            if (x.size() != y.size()) return x.size() < y.size();
            if (const int c = x.compare(y); c != 0) return c < 0;
            continue;
        }
        if (a[i] != b[j]) return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]);
        ++i, ++j;
    }
    if (i < a.size() || j < b.size()) return j < b.size();
    return a < b;  // the same but for leading zeros: still one order
}

bool walk_content_packs(std::span<const uint8_t> root, const ContentMetadata& metadata, const ReadContentPack& read_pack,
                        const std::function<void(ContentPackRows&&)>& take, const std::function<bool()>& stop) {
    std::span<const ContentTypeInfo> types;
    std::span<const ContentNamespace> namespaces;
    if (metadata.type_infos) types = *metadata.type_infos;
    if (metadata.namespaces) namespaces = *metadata.namespaces;
    std::vector<uint8_t> own;
    for (uint32_t n = 0; n < kMaxPacks; ++n) {
        if (stop && stop()) return false;
        const uint32_t file_id = CONTENT_ROOT_FILE_ID + n;
        if (n != 0) own = read_pack(file_id);
        const std::span<const uint8_t> bytes = n == 0 ? root : std::span<const uint8_t>(own);
        auto rows = read_content_objects(bytes, types, namespaces);
        if (!rows) break;
        take({file_id, bytes, std::move(*rows)});
    }
    return true;
}

// ------------------------------------------------------------- building --

struct ContentStoreBuilder {
    std::shared_ptr<ContentObjectStore> store{new ContentObjectStore()};
    ContentObjectStore& s = *store;
    std::function<bool()> stop;
    static constexpr uint32_t kNone = ContentObjectStore::kNone;

    bool stopped() const { return stop && stop(); }

    void add_pack(ContentPackRows&& p, std::span<const uint32_t> file_refs, size_t namespaces) {
        const auto first = static_cast<uint32_t>(s.objects_.size());
        const auto pack = static_cast<uint8_t>(s.packs_.size());
        s.packs_.push_back(p.file_id);
        s.pack_first_.push_back(first);
        for (const ContentObjectRow& r : p.rows) {
            ContentObjectStore::Object o;
            o.type = r.type;
            o.offset = r.offset;
            // One folder more than the table has takes the objects without a valid one.
            o.folder = static_cast<uint32_t>(std::min<size_t>(r.namespace_index, namespaces));
            if (r.root_index && *r.root_index < p.rows.size()) o.top = first + *r.root_index;
            o.uid = r.uid.value_or(0);
            o.data_id = r.data_id.value_or(0);
            o.has_ids = static_cast<uint8_t>((r.uid ? 1 : 0) | (r.data_id ? 2 : 0));
            o.has_code = !r.name_code.empty();
            o.code = pack_code(r.name_code);
            o.pack = pack;
            // The label is made here, while the row is at hand, for the search text.
            const ContentObjectLabel label = s.index_->label(r);
            o.proven = label.name_proven;
            s.name_at_.push_back(static_cast<uint32_t>(s.names_.size()));
            for (const char c : label.name) s.names_ += lower(c);
            s.names_ += '\n';
            s.objects_.push_back(o);
        }
        if (const auto files = read_content_object_files(p.bytes, file_refs))
            for (const ContentObjectFile& f : *files) s.uses_.push_back({first + f.row, f.file_id});
    }

    void set_index(std::unique_ptr<ContentObjectIndex> index) { s.index_ = std::move(index); }

    /// After the last pack: the end marks.
    void end_packs() {
        s.pack_first_.push_back(static_cast<uint32_t>(s.objects_.size()));
        s.name_at_.push_back(static_cast<uint32_t>(s.names_.size()));
        s.objects_.shrink_to_fit();
        s.name_at_.shrink_to_fit();
        s.names_.shrink_to_fit();
    }

    /// Every part points at an object that is no part itself. A damaged pack may chain or
    /// loop them: a chain is followed to its end, a loop is cut.
    void link_tops() {
        for (uint32_t i = 0; i < s.objects_.size(); ++i) {
            uint32_t top = s.objects_[i].top;
            for (size_t step = 0; top != kNone; ++step) {
                if (top == i || step == kMaxTreeDepth) {
                    top = kNone;
                    break;
                }
                const uint32_t next = s.objects_[top].top;
                if (next == kNone) break;
                top = next;
            }
            s.objects_[i].top = top;
        }
        for (auto& o : s.objects_)
            if (o.top != kNone && s.objects_[o.top].top != kNone) o.top = kNone;
        for (uint32_t i = 0; i < s.objects_.size(); ++i)
            if (s.objects_[i].top != kNone) s.parts_.push_back(i);
        std::stable_sort(s.parts_.begin(), s.parts_.end(),
                         [&](uint32_t a, uint32_t b) { return s.objects_[a].top < s.objects_[b].top; });
        s.parts_.shrink_to_fit();
    }

    void build_folders(std::span<const ContentNamespace> rows) {
        const size_t n = rows.size() + 1;
        s.folders_.resize(n);
        std::vector<uint32_t> parent(n, kNone);
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].parent_index && *rows[i].parent_index < rows.size() && *rows[i].parent_index != i)
                parent[i] = *rows[i].parent_index;
        std::vector<uint32_t> first(n + 1, 0), kids;
        const auto group = [&] {  // the children of folder f are kids[first[f] .. first[f + 1])
            std::fill(first.begin(), first.end(), 0u);
            for (const uint32_t p : parent)
                if (p != kNone) ++first[p + 1];
            for (size_t i = 1; i <= n; ++i) first[i] += first[i - 1];
            kids.assign(first[n], 0);
            std::vector<uint32_t> at(first.begin(), first.end() - 1);
            for (uint32_t i = 0; i < n; ++i)
                if (parent[i] != kNone) kids[at[parent[i]]++] = i;
        };
        group();
        // Breadth first from the roots. A row below the depth limit, and a loop, which no
        // root reaches, become roots of their own.
        std::vector<uint16_t> depth(n, 0);
        std::vector<bool> seen(n, false);
        std::vector<uint32_t>& queue = s.top_down_;
        queue.reserve(n);
        const auto spread = [&](size_t from) {
            for (size_t at = from; at < queue.size(); ++at) {
                const uint32_t f = queue[at];
                for (uint32_t k = first[f]; k < first[f + 1]; ++k) {
                    const uint32_t c = kids[k];
                    if (seen[c]) continue;
                    seen[c] = true;
                    if (depth[f] + 1u >= kMaxTreeDepth) parent[c] = kNone;
                    else depth[c] = static_cast<uint16_t>(depth[f] + 1);
                    queue.push_back(c);
                }
            }
        };
        for (uint32_t i = 0; i < n; ++i)
            if (parent[i] == kNone) seen[i] = true, queue.push_back(i);
        spread(0);
        for (uint32_t i = 0; i < n; ++i) {
            if (seen[i]) continue;
            parent[i] = kNone;
            seen[i] = true;
            const size_t from = queue.size();
            queue.push_back(i);
            spread(from);
        }

        std::vector<std::string> sort_names(n);
        for (uint32_t i = 0; i < n; ++i) {
            auto& f = s.folders_[i];
            f.parent = parent[i];
            const std::string_view path = i < rows.size() ? s.index_->folder(i) : std::string_view("(no folder)");
            const size_t dot = path.rfind('.');
            f.name = path.substr(dot == std::string_view::npos ? 0 : dot + 1);
            f.name_proven = i < rows.size() && !f.name.empty() && f.name.front() != '~';
            f.path_proven = i < rows.size() && s.index_->folder_proven(i);
            sort_names[i] = lowered(f.name);
        }
        group();
        const auto before = [&](uint32_t a, uint32_t b) {
            if (s.folders_[a].name_proven != s.folders_[b].name_proven) return s.folders_[a].name_proven;
            if (natural_less(sort_names[a], sort_names[b])) return true;
            if (natural_less(sort_names[b], sort_names[a])) return false;
            return a < b;
        };
        for (uint32_t i = 0; i < n; ++i) {
            s.folders_[i].first_child = first[i];
            s.folders_[i].child_count = first[i + 1] - first[i];
            std::sort(kids.begin() + first[i], kids.begin() + first[i + 1], before);
            if (parent[i] == kNone) s.roots_.push_back(i);
        }
        std::sort(s.roots_.begin(), s.roots_.end(), before);
        s.children_ = std::move(kids);
    }

    bool sort_objects() {
        const size_t folders = s.folders_.size();
        std::vector<uint32_t> first(folders + 1, 0);
        for (const auto& o : s.objects_)
            if (o.top == kNone) ++first[o.folder + 1];
        for (size_t i = 1; i <= folders; ++i) first[i] += first[i - 1];
        struct Key {
            uint64_t rank;    // 0 for a proven name, else kind, type and value
            uint32_t object;
        };
        std::vector<Key> keys(first[folders]);
        std::vector<uint32_t> at(first.begin(), first.end() - 1);
        for (uint32_t i = 0; i < s.objects_.size(); ++i) {
            const auto& o = s.objects_[i];
            if (o.top != kNone) continue;
            const uint64_t type = std::min<uint32_t>(o.type, 0xFFFFFF);
            const uint64_t kind = o.proven ? 0 : o.has_code ? 1 : (o.has_ids & 1) ? 2 : 3;
            const uint64_t value = o.has_code ? o.code : o.uid;
            keys[at[o.folder]++] = {kind == 0 ? 0 : kind << 60 | type << 32 | value, i};
        }
        const auto name = [&](uint32_t i) {
            return std::string_view(s.names_).substr(s.name_at_[i], s.name_at_[i + 1] - 1 - s.name_at_[i]);
        };
        for (size_t f = 0; f < folders; ++f) {
            if (f % 1024 == 0 && stopped()) return false;
            std::sort(keys.begin() + first[f], keys.begin() + first[f + 1], [&](const Key& a, const Key& b) {
                if (a.rank != b.rank) return a.rank < b.rank;
                if (a.rank == 0) {
                    if (natural_less(name(a.object), name(b.object))) return true;
                    if (natural_less(name(b.object), name(a.object))) return false;
                }
                return a.object < b.object;
            });
            s.folders_[f].first_object = first[f];
            s.folders_[f].object_count = first[f + 1] - first[f];
        }
        s.order_.reserve(keys.size());
        for (const Key& k : keys) s.order_.push_back(k.object);
        return true;
    }

    void finish_files_and_types() {
        s.uses_.shrink_to_fit();
        s.uses_by_file_.resize(s.uses_.size());
        for (uint32_t i = 0; i < s.uses_.size(); ++i) s.uses_by_file_[i] = i;
        std::sort(s.uses_by_file_.begin(), s.uses_by_file_.end(), [&](uint32_t a, uint32_t b) {
            return s.uses_[a].file_id != s.uses_[b].file_id ? s.uses_[a].file_id < s.uses_[b].file_id : a < b;
        });
        std::vector<uint32_t> types;
        for (const auto& o : s.objects_)
            if (types.empty() || types.back() != o.type) types.push_back(o.type);
        std::sort(types.begin(), types.end());
        types.erase(std::unique(types.begin(), types.end()), types.end());
        types.shrink_to_fit();
        s.types_ = std::move(types);
    }
};

ContentStoreLoad load_content_objects(const ReadContentPack& read_pack, const std::function<void(size_t)>& progress,
                                      const std::function<bool()>& stop, std::string_view object_table,
                                      std::string_view namespace_table) {
    ContentStoreLoad out;
    const auto halted = [&] { return out.stopped = stop && stop(); };
    if (halted()) return out;
    const std::vector<uint8_t> root = read_pack(CONTENT_ROOT_FILE_ID);
    if (root.empty()) {
        out.error = "This archive has no content database.";
        return out;
    }
    const auto metadata = parse_content_metadata(root);
    if (!metadata || !metadata->type_infos || metadata->type_infos->empty() || !metadata->namespaces) {
        out.error = "The first content pack did not read.";
        return out;
    }
    const std::vector<uint32_t> file_refs = read_content_file_refs(root);
    ContentStoreBuilder b;
    b.stop = stop;
    b.set_index(std::make_unique<ContentObjectIndex>(*metadata->namespaces, object_table, namespace_table));
    size_t done = 0;
    const bool whole = walk_content_packs(root, *metadata, read_pack, [&](ContentPackRows&& p) {
        b.add_pack(std::move(p), file_refs, metadata->namespaces->size());
        if (progress) progress(++done);
    }, stop);
    if (!whole || halted()) {
        out.stopped = true;
        return out;
    }
    b.end_packs();
    b.link_tops();
    if (halted()) return out;
    b.build_folders(*metadata->namespaces);
    if (!b.sort_objects()) {
        out.stopped = true;
        return out;
    }
    b.finish_files_and_types();
    out.store = b.store;
    return out;
}

// ------------------------------------------------------------- reading --

std::optional<uint32_t> ContentObjectStore::uid(uint32_t object) const {
    const Object& o = objects_[object];
    return (o.has_ids & 1) ? std::optional<uint32_t>(o.uid) : std::nullopt;
}

std::optional<uint32_t> ContentObjectStore::data_id(uint32_t object) const {
    const Object& o = objects_[object];
    return (o.has_ids & 2) ? std::optional<uint32_t>(o.data_id) : std::nullopt;
}

std::string ContentObjectStore::name_code(uint32_t object) const {
    const Object& o = objects_[object];
    return o.has_code ? unpack_code(o.code) : std::string();
}

ContentObjectLabel ContentObjectStore::label(uint32_t object) const {
    ContentObjectRow r;
    r.type = objects_[object].type;
    r.namespace_index = objects_[object].folder;
    r.uid = uid(object);
    r.name_code = name_code(object);
    return index_->label(r);
}

ContentObjectId ContentObjectStore::id(uint32_t object) const {
    return {packs_[objects_[object].pack], objects_[object].offset};
}

uint32_t ContentObjectStore::find(const ContentObjectId& id) const {
    const auto pack = std::find(packs_.begin(), packs_.end(), id.pack_file_id);
    if (pack == packs_.end()) return kNone;
    const auto p = static_cast<size_t>(pack - packs_.begin());
    for (uint32_t i = pack_first_[p]; i < pack_first_[p + 1]; ++i)
        if (objects_[i].offset == id.offset) return i;
    return kNone;
}

std::span<const uint32_t> ContentObjectStore::parts(uint32_t top) const {
    const auto lo = std::partition_point(parts_.begin(), parts_.end(), [&](uint32_t p) { return objects_[p].top < top; });
    auto hi = lo;
    while (hi != parts_.end() && objects_[*hi].top == top) ++hi;
    return std::span<const uint32_t>(parts_).subspan(static_cast<size_t>(lo - parts_.begin()), static_cast<size_t>(hi - lo));
}

std::string_view ContentObjectStore::folder_path(uint32_t folder) const {
    const std::string_view path = index_->folder(folder);
    return path.empty() ? folders_[folder].name : path;
}

std::span<const uint32_t> ContentObjectStore::child_folders(uint32_t folder) const {
    return std::span<const uint32_t>(children_).subspan(folders_[folder].first_child, folders_[folder].child_count);
}

std::span<const uint32_t> ContentObjectStore::folder_objects(uint32_t folder) const {
    return std::span<const uint32_t>(order_).subspan(folders_[folder].first_object, folders_[folder].object_count);
}

std::vector<uint32_t> ContentObjectStore::files(uint32_t object) const {
    std::vector<uint32_t> out;
    for (auto it = std::partition_point(uses_.begin(), uses_.end(), [&](const Use& u) { return u.object < object; });
         it != uses_.end() && it->object == object; ++it)
        out.push_back(it->file_id);
    return out;
}

std::vector<uint32_t> ContentObjectStore::users_of(uint32_t file_id) const {
    std::vector<uint32_t> out;
    if (file_id == 0) return out;
    for (auto it = std::partition_point(uses_by_file_.begin(), uses_by_file_.end(),
                                        [&](uint32_t u) { return uses_[u].file_id < file_id; });
         it != uses_by_file_.end() && uses_[*it].file_id == file_id; ++it)
        out.push_back(uses_[*it].object);
    return out;
}

uint32_t ContentObjectStore::object_at(size_t at) const {
    return static_cast<uint32_t>(std::upper_bound(name_at_.begin(), name_at_.end(), at) - name_at_.begin()) - 1;
}

size_t ContentObjectStore::memory_bytes() const {
    size_t n = sizeof *this + bytes_of(objects_) + bytes_of(packs_) + bytes_of(pack_first_) + bytes_of(folders_) +
               bytes_of(roots_) + bytes_of(children_) + bytes_of(top_down_) + bytes_of(order_) + bytes_of(parts_) +
               bytes_of(uses_) + bytes_of(uses_by_file_) + names_.capacity() + bytes_of(name_at_) + bytes_of(types_);
    // The index: a path and a code per folder, a name and a hash entry per known name.
    for (uint32_t i = 0; i < folders_.size(); ++i) n += index_->folder(i).size() + sizeof(std::string) + sizeof(std::u16string);
    return n + index_->names().size() * 96;
}

} // namespace castlemist::cschema
