/// @file
/// @brief The field compare of two packfiles (castlemist/extract/struct_compare.h).

#include "castlemist/extract/struct_compare.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <optional>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>

#include <nlohmann/json.hpp>

namespace castlemist::extract {
namespace {

constexpr uint32_t kNone = FieldDiff::kNone;
constexpr size_t kMostKeyed = 300000;   // elements of an array whose id fields are read
constexpr size_t kKeyFields = 4;        // id fields tried

using Elements = BinaryParser::Elements;

bool is_text(const std::string& type) { return type == "wchar_ptr" || type == "char_ptr"; }
bool is_pointer(const std::string& type) {
    return is_text(type) || type == "filename" || type == "fileref" || type == "ptr" || type == "variant" || type == "array_ptr" ||
           type == "ptr_array_ptr";
}
bool is_float(const std::string& type) { return type.starts_with("float") || type == "double"; }

/// "GEOM  (v66)" is chunk GEOM, version "66".
std::pair<std::string, std::string> chunk_name(const std::string& name) {
    const size_t at = name.find("  (v");
    if (at == std::string::npos) return {name, {}};
    return {name.substr(0, at), name.substr(at + 4, name.size() - at - 5)};
}

struct Stopped {};

/// Stops the compare of a file too large, keeping what there is.
struct Budget {
    CompareProgress* progress = nullptr;
    uint64_t left = kMostFields;
    size_t kept = 0;
    bool too_big = false, cut = false;

    void step() {
        if (progress && progress->stop.load(std::memory_order_relaxed)) throw Stopped{};
        if (left == 0) too_big = true;
        else --left;
    }
    void done(float part) {
        if (progress) progress->done.store(part, std::memory_order_relaxed);
    }
};

/// The part of the whole a step is, for the progress bar.
struct Span {
    float from = 0, to = 1;
    Span part(size_t i, size_t n) const {
        const float w = (to - from) / static_cast<float>(n ? n : 1);
        return {from + w * static_cast<float>(i), from + w * static_cast<float>(i + 1)};
    }
};

class Comparer {
public:
    Comparer(ParsedFile& a, ParsedFile& b, Budget& budget) : a_(a), b_(b), budget_(budget) {}

    FieldDiff root() { return fields(*a_.root(), *b_.root(), {}, 0); }
    uint64_t unknown() const { return unknown_; }

private:
    ParsedFile& a_;
    ParsedFile& b_;
    Budget& budget_;
    uint64_t unknown_ = 0;

    /// Values below @p node.
    uint64_t count(ParsedFile& file, ParsedNode& node) {
        budget_.step();
        const size_t n = node.childCount();
        if (!n || budget_.too_big) return 1;
        if (const auto e = file.elements(node); e && e->leaves) return static_cast<uint64_t>(n) * e->leaves;
        uint64_t total = 0;
        if (BinaryParser::isArray(node)) {
            for (size_t i = 0; i < n; ++i)
                if (const ParsedNodePtr c = file.childAt(node, i)) total += count(file, *c);
        } else {
            file.expand(node);
            for (const ParsedNodePtr& c : node.children) total += count(file, *c), drop(*c);
        }
        return total;
    }

    /// These files are read once: what was compared can go.
    static void drop(ParsedNode& node) {
        node.children = {};
        node.pending.reset();
    }

    static std::string_view stored(ParsedFile& f, const ParsedNode& n) {
        const size_t size = f.bytes().size(), at = std::min(n.offset, size);
        return {reinterpret_cast<const char*>(f.bytes().data()) + at, std::min(n.size, size - at)};
    }

    /// The text a wide string pointer points to, as stored (the row shows other letters as "?").
    static std::string_view wide_text(ParsedFile& f, const ParsedNode& n) {
        const std::vector<uint8_t>& d = f.bytes();
        if (n.size > 8 || n.offset + n.size > d.size()) return {};
        uint64_t rel = 0;
        std::memcpy(&rel, d.data() + n.offset, n.size);
        if (!rel || rel >= d.size() - n.offset) return {};
        const size_t at = n.offset + static_cast<size_t>(rel);
        size_t end = at;
        while (end + 1 < d.size() && (d[end] || d[end + 1])) end += 2;
        return {reinterpret_cast<const char*>(d.data()) + at, end - at};
    }

    bool same_value(const ParsedNode& a, const ParsedNode& b) {
        if (a.typeName == "chunk" && b.typeName == "chunk") return stored(a_, a) == stored(b_, b);   // no fields are known
        if (a.valueString != b.valueString) return false;
        if (a.typeName != b.typeName) return true;
        if (a.typeName == "wchar_ptr") return wide_text(a_, a) == wide_text(b_, b);
        // A number's text is rounded.
        return a.size != b.size || is_pointer(a.typeName) || a.typeName == "array" || stored(a_, a) == stored(b_, b);
    }

    FieldDiff compare(ParsedNode& a, ParsedNode& b, Span span, int depth) {
        budget_.step();
        FieldDiff d;
        const bool la = a.isLeaf(), lb = b.isLeaf();
        if (budget_.too_big) {
            d.fields = 1;
        } else if (la && lb) {
            d.fields = 1;
            if (!same_value(a, b)) {
                d.state = FieldState::Changed, d.differ = 1;
                if (a.typeName == "chunk" && b.typeName == "chunk") ++unknown_;
            }
        } else if (la || lb) {
            d.state = FieldState::Changed;
            d.fields = d.differ = la ? count(b_, b) : count(a_, a);
        } else {
            d = BinaryParser::isArray(a) && BinaryParser::isArray(b) ? list(a, b, span, depth) : fields(a, b, span, depth);
        }
        if (a.typeName == "chunk" && b.typeName == "chunk" && a.name != b.name) {   // another version
            ++d.fields, ++d.differ;
            d.state = FieldState::Changed;
        }
        return d;
    }

    // ---- what goes with what

    using Pairs = std::vector<std::pair<uint32_t, uint32_t>>;

    /// Pairs in the left's order from what each left one goes with; those only the right has come
    /// where they are in the right.
    static Pairs in_order(const std::vector<uint32_t>& right_of, size_t nb) {
        std::vector<bool> taken(nb, false);
        for (const uint32_t r : right_of)
            if (r != kNone) taken[r] = true;
        Pairs out;
        size_t next = 0;
        const auto until = [&](size_t end) {
            for (; next < end; ++next)
                if (!taken[next]) out.emplace_back(kNone, static_cast<uint32_t>(next));
        };
        for (size_t l = 0; l < right_of.size(); ++l) {
            if (right_of[l] != kNone) until(right_of[l]);
            out.emplace_back(static_cast<uint32_t>(l), right_of[l]);
        }
        until(nb);
        return out;
    }

    /// By name, the first with the first of the same name.
    static std::vector<uint32_t> by_key(const std::vector<std::string>& a, const std::vector<std::string>& b) {
        std::unordered_map<std::string_view, std::vector<uint32_t>> at;
        for (size_t i = b.size(); i-- > 0;) at[b[i]].push_back(static_cast<uint32_t>(i));   // the first is at the back
        std::vector<uint32_t> out(a.size(), kNone);
        for (size_t i = 0; i < a.size(); ++i)
            if (const auto it = at.find(a[i]); it != at.end() && !it->second.empty()) {
                out[i] = it->second.back();
                it->second.pop_back();
            }
        return out;
    }

    /// Marks the pairs that are out of order: all but the longest run that goes forward.
    static std::vector<bool> moved(const Pairs& pairs) {
        std::vector<bool> out(pairs.size(), false);
        std::vector<size_t> tail, before(pairs.size(), SIZE_MAX);
        bool any = false;
        uint32_t last = 0;
        for (size_t i = 0; i < pairs.size(); ++i) {
            const auto [l, r] = pairs[i];
            if (l == kNone || r == kNone) continue;
            any = any || r < last;
            last = r;
            out[i] = true;
            const auto at = std::lower_bound(tail.begin(), tail.end(), r, [&](size_t t, uint32_t v) { return pairs[t].second < v; });
            if (at != tail.begin()) before[i] = *(at - 1);
            if (at == tail.end()) tail.push_back(i);
            else *at = i;
        }
        if (!any) return std::vector<bool>(pairs.size(), false);
        for (size_t i = tail.back(); i != SIZE_MAX; i = before[i]) out[i] = false;
        return out;
    }

    /// The elements matched by their own ids or names, when they have some that tell them apart.
    std::optional<std::vector<uint32_t>> keyed(ParsedNode& a, ParsedNode& b) {
        const size_t na = a.childCount(), nb = b.childCount();
        if (na > kMostKeyed || nb > kMostKeyed) return std::nullopt;
        const ParsedNodePtr fa = a_.childAt(a, 0), fb = b_.childAt(b, 0);
        if (!fa || !fb) return std::nullopt;
        std::vector<std::vector<std::string>> ka, kb;   // by id field
        if (fa->isLeaf() || fb->isLeaf()) {
            // Names and files in a list: they are their own key, when some were put in or taken out.
            if (na == nb || !is_pointer(fa->typeName) || !is_pointer(fb->typeName)) return std::nullopt;
            const auto read = [this](ParsedFile& f, ParsedNode& list, size_t n) {
                std::vector<std::string> out(n);
                for (size_t i = 0; i < n; ++i) {
                    budget_.step();
                    if (const ParsedNodePtr c = f.childAt(list, i)) out[i] = c->valueString;
                }
                return out;
            };
            ka.push_back(read(a_, a, na));
            kb.push_back(read(b_, b, nb));
        } else {
            a_.expand(*fa);
            b_.expand(*fb);
            struct Field {
                int rank;
                size_t a, b;
            };
            std::vector<Field> ids;
            for (size_t i = 0; i < fa->children.size(); ++i) {
                const ParsedNode& c = *fa->children[i];
                const int rank = key_rank(c.name);
                if (!rank || !c.isLeaf() || is_float(c.typeName)) continue;
                for (size_t k = 0; k < fb->children.size(); ++k)
                    if (fb->children[k]->name == c.name && fb->children[k]->isLeaf()) {
                        ids.push_back({rank, i, k});
                        break;
                    }
            }
            if (ids.empty()) return std::nullopt;
            std::ranges::stable_sort(ids, {}, &Field::rank);
            if (ids.size() > kKeyFields) ids.resize(kKeyFields);
            const auto read = [&](ParsedFile& f, ParsedNode& list, size_t n, bool left) {
                std::vector<std::vector<std::string>> out(ids.size(), std::vector<std::string>(n));
                for (size_t i = 0; i < n; ++i) {
                    budget_.step();
                    const ParsedNodePtr c = f.childAt(list, i);
                    if (!c) continue;
                    f.expand(*c);
                    for (size_t k = 0; k < ids.size(); ++k)
                        if (const size_t at = left ? ids[k].a : ids[k].b; at < c->children.size()) out[k][i] = c->children[at]->valueString;
                }
                return out;
            };
            ka = read(a_, a, na, true);
            kb = read(b_, b, nb, false);
        }
        const auto kinds = [](const std::vector<std::string>& v) {
            std::unordered_map<std::string_view, int> seen;
            for (const std::string& s : v) seen.emplace(s, 0);
            return seen.size();
        };
        std::optional<std::vector<uint32_t>> best;
        size_t most = 0;
        for (size_t k = 0; k < ka.size(); ++k) {
            if (kinds(ka[k]) * 10 < na * 9 || kinds(kb[k]) * 10 < nb * 9) continue;
            std::vector<uint32_t> to = by_key(ka[k], kb[k]);
            const size_t both = to.size() - static_cast<size_t>(std::ranges::count(to, kNone));
            if (both > most) most = both, best = std::move(to);
        }
        if (most * 3 < std::min(na, nb)) return std::nullopt;   // no id, or the lists have little in common
        return best;
    }

    // ---- the parts

    /// Adds @p c to @p d; a pair like the one before it becomes one run with it.
    void add(FieldDiff& d, FieldDiff&& c, bool runs) {
        d.fields += c.fields;
        d.differ += c.differ;
        if (runs && c.children.empty() && !c.moved && !c.cut && !d.children.empty()) {
            FieldDiff& p = d.children.back();
            const auto next = [&](uint32_t from, uint32_t to) { return from == kNone ? to == kNone : to != kNone && from + p.run == to; };
            const bool one_value = c.state != FieldState::Changed || (c.fields == 1 && p.fields == p.run);
            if (p.state == c.state && p.children.empty() && !p.moved && !p.cut && one_value && next(p.left, c.left) && next(p.right, c.right)) {
                p.run += c.run;
                p.fields += c.fields;
                p.differ += c.differ;
                return;
            }
        }
        if (budget_.kept >= kMostKept) {
            budget_.cut = d.cut = true;
            return;
        }
        ++budget_.kept;
        d.children.push_back(std::move(c));
    }

    FieldDiff finish(FieldDiff d) {
        d.state = d.differ ? FieldState::Changed : FieldState::Equal;
        if (!d.differ) {
            budget_.kept -= std::min(budget_.kept, d.children.size());
            d.children = {};
            d.cut = false;
        }
        d.children.shrink_to_fit();
        return d;
    }

    FieldDiff one_side(ParsedFile& file, ParsedNode* node, bool left, size_t at) {
        FieldDiff c;
        c.state = left ? FieldState::OnlyLeft : FieldState::OnlyRight;
        (left ? c.left : c.right) = static_cast<uint32_t>(at);
        c.fields = c.differ = node ? count(file, *node) : 1;
        return c;
    }

    FieldDiff fields(ParsedNode& a, ParsedNode& b, Span span, int depth) {
        a_.expand(a);
        b_.expand(b);
        const auto names = [](const ParsedNode& n) {
            std::vector<std::string> out;
            for (const ParsedNodePtr& c : n.children) out.push_back(c->typeName == "chunk" ? chunk_name(c->name).first : c->name);
            return out;
        };
        const std::vector<std::string> na = names(a), nb = names(b);
        std::vector<uint32_t> to;
        if (na == nb)
            for (uint32_t i = 0; i < na.size(); ++i) to.push_back(i);
        else to = by_key(na, nb);
        const Pairs pairs = in_order(to, nb.size());
        // A chunk takes as long as it is large.
        std::vector<float> until;
        float all = 0;
        for (const auto& [l, r] : pairs) {
            all += depth ? 1.0f : 1.0f + static_cast<float>((l == kNone ? 0 : a.children[l]->size) + (r == kNone ? 0 : b.children[r]->size));
            until.push_back(all);
        }
        FieldDiff d;
        for (size_t i = 0; i < pairs.size(); ++i) {
            const auto [l, r] = pairs[i];
            const float wide = span.to - span.from;
            const Span mine{span.from + wide * (i ? until[i - 1] / all : 0), span.from + wide * until[i] / all};
            FieldDiff c;
            if (l == kNone) {
                c = one_side(b_, b.children[r].get(), false, r);
            } else if (r == kNone) {
                c = one_side(a_, a.children[l].get(), true, l);
            } else {
                c = compare(*a.children[l], *b.children[r], mine, depth + 1);
                c.left = l, c.right = r;
            }
            if (l != kNone) drop(*a.children[l]);
            if (r != kNone) drop(*b.children[r]);
            add(d, std::move(c), false);
            if (depth < 4) budget_.done(mine.to);
        }
        return finish(std::move(d));
    }

    FieldDiff list(ParsedNode& a, ParsedNode& b, Span span, int depth) {
        const size_t na = a.childCount(), nb = b.childCount();
        const std::optional<Elements> ea = a_.elements(a), eb = b_.elements(b);
        // Without a pointer in them, elements are equal when their bytes are.
        bool plain = ea && eb && ea->leaves && ea->each == eb->each && ea->leaves == eb->leaves && ea->numbers == eb->numbers;
        if (plain && ea->def != eb->def) {
            const ParsedNodePtr x = a_.childAt(a, 0), y = b_.childAt(b, 0);
            plain = ea->numbers && x && y && x->typeName == y->typeName;
        }
        const uint8_t *pa = a_.bytes().data(), *pb = b_.bytes().data();
        const auto equal_bytes = [&](size_t i, size_t k) {
            return std::memcmp(pa + ea->at + i * ea->each, pb + eb->at + k * eb->each, ea->each) == 0;
        };
        FieldDiff d;
        const auto pair = [&](size_t i, size_t k, Span s) {
            FieldDiff c;
            const bool same = plain && equal_bytes(i, k);
            if (same || (plain && ea->numbers)) {
                c.fields = ea->leaves;
                if (!same) c.state = FieldState::Changed, c.differ = 1;
                if ((i & 0xFFF) == 0) budget_.step();
            } else if (const ParsedNodePtr x = a_.childAt(a, i), y = b_.childAt(b, k); x && y) {
                c = compare(*x, *y, s, depth + 1);
            } else {
                c.fields = 1;
            }
            c.left = static_cast<uint32_t>(i), c.right = static_cast<uint32_t>(k);
            return c;
        };
        const auto alone = [&](bool left, size_t i) {
            ParsedFile& f = left ? a_ : b_;
            if (const auto& e = left ? ea : eb; e && e->leaves) {
                FieldDiff c;
                c.state = left ? FieldState::OnlyLeft : FieldState::OnlyRight;
                (left ? c.left : c.right) = static_cast<uint32_t>(i);
                c.fields = c.differ = e->leaves;
                return c;
            }
            const ParsedNodePtr n = f.childAt(left ? a : b, i);
            return one_side(f, n.get(), left, i);
        };
        const auto shown = [&](size_t i, size_t n) {
            if (depth < 4 && (i & 63) == 0) budget_.done(span.part(i, n).from);
        };

        if (plain && na == nb && std::memcmp(pa + ea->at, pb + eb->at, na * ea->each) == 0) {
            d.fields = static_cast<uint64_t>(na) * ea->leaves;
            return d;
        }
        if (!plain || !ea->numbers)
            if (const auto to = keyed(a, b)) {
                const Pairs pairs = in_order(*to, nb);
                const std::vector<bool> other_place = moved(pairs);
                for (size_t i = 0; i < pairs.size(); ++i) {
                    const auto [l, r] = pairs[i];
                    FieldDiff c = l == kNone ? alone(false, r) : r == kNone ? alone(true, l) : pair(l, r, span.part(i, pairs.size()));
                    if (other_place[i]) {
                        c.moved = true;
                        c.state = FieldState::Changed;
                        c.differ = std::max<uint64_t>(c.differ, 1);
                    }
                    add(d, std::move(c), true);
                    shown(i, pairs.size());
                }
                return finish(std::move(d));
            }

        // By place. A longer list was most likely put into or cut somewhere: the equal elements at
        // its end go with each other.
        size_t from = 0, back = 0;
        const size_t both = std::min(na, nb);
        std::optional<FieldDiff> next;   // of from and from, when it was compared already
        if (na != nb) {
            while (from < both) {
                FieldDiff c = pair(from, from, span.part(from, na + nb));
                if (c.state != FieldState::Equal) {
                    next = std::move(c);
                    break;
                }
                add(d, std::move(c), true);
                shown(from++, na + nb);
            }
            while (back < both - from && pair(na - 1 - back, nb - 1 - back, span.part(from + back, na + nb)).state == FieldState::Equal) ++back;
        }
        const size_t mid = both - from - back;
        for (size_t i = from; i < from + mid; ++i) {
            add(d, i == from && next ? std::move(*next) : pair(i, i, span.part(i, both)), true);
            shown(i, both);
        }
        for (size_t i = from + mid; i < na - back; ++i) add(d, alone(true, i), true);
        for (size_t i = from + mid; i < nb - back; ++i) add(d, alone(false, i), true);
        for (size_t i = back; i-- > 0;) add(d, pair(na - 1 - i, nb - 1 - i, span), true);
        return finish(std::move(d));
    }
};

// ---------------------------------------------------------------- words --

std::string number(uint64_t n) {
    std::string s = std::to_string(n);
    for (size_t i = s.size(); i > 3;) s.insert(i -= 3, 1, ',');
    return s;
}

/// "1.500000, 0.000000" without the zeros nobody needs.
std::string tidy(const std::string& text) {
    std::string out;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find(", ", at), text.size());
        std::string one = text.substr(at, end - at);
        if (one.find('.') != std::string::npos && one.find_first_not_of("-0123456789.") == std::string::npos) {
            while (one.back() == '0') one.pop_back();
            if (one.back() == '.') one.pop_back();
            if (one == "-0") one = "0";
        }
        out += (at ? ", " : "") + one;
        at = end + 2;
    }
    return out;
}

std::string value_of(const ParsedNode* n) {
    if (!n) return {};
    if (n->typeName == "chunk") {
        const std::string version = chunk_name(n->name).second;
        return (version.empty() ? "" : "version " + version) + (n->isLeaf() ? ", fields not known" : "");
    }
    if (n->isLeaf()) {
        if (n->valueString == "(null)") return "none";
        if (n->valueString == "count=0" || n->valueString == "[0]") return "empty";
        return is_float(n->typeName) ? tidy(n->valueString) : n->valueString;
    }
    if (n->typeName == "array" || n->typeName == "array_ptr" || n->typeName == "ptr_array_ptr")
        return number(n->childCount()) + (n->childCount() == 1 ? " entry" : " entries");
    return {};
}

std::string hex_of(ParsedFile& f, const ParsedNode& n) {
    static const char kDigits[] = "0123456789ABCDEF";
    std::string out;
    for (size_t i = n.offset; i < n.offset + n.size && i < f.bytes().size(); ++i) {
        if (!out.empty()) out += ' ';
        out += kDigits[f.bytes()[i] >> 4];
        out += kDigits[f.bytes()[i] & 15];
    }
    return out;
}

std::string name_of(const ParsedNode* l, const ParsedNode* r) {
    const std::string& a = l ? l->name : r->name;
    if ((l ? l : r)->typeName == "chunk") return chunk_name(a).first;
    if (!l || !r || l->name == r->name) return a;
    const size_t i = a.rfind('['), k = r->name.rfind('[');
    if (i == std::string::npos || k == std::string::npos) return a;
    return a.substr(0, a.size() - 1) + " \u2192 " + r->name.substr(k + 1);   // "meshes[3 → 5]"
}

/// Both sides' values; the bytes too when two that differ read alike.
std::pair<std::string, std::string> values_of(const StructCompare& c, const ParsedNode* l, const ParsedNode* r, bool changed) {
    std::pair<std::string, std::string> v{value_of(l), value_of(r)};
    if (changed && l && r && l->isLeaf() && r->isLeaf() && v.first == v.second && l->typeName != "chunk" && !is_pointer(l->typeName) &&
        l->typeName != "array")
        v.first += " (" + hex_of(*c.left, *l) + ")", v.second += " (" + hex_of(*c.right, *r) + ")";
    return v;
}

} // namespace

int key_rank(const std::string& name) {
    static constexpr std::string_view kWhole[] = {"guid", "uid", "id", "token", "name", "key", "filename", "fileid", "hash"};
    std::string low;
    for (const char ch : name) low += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    for (size_t i = 0; i < std::size(kWhole); ++i)
        if (low == kWhole[i]) return static_cast<int>(i) + 1;
    static constexpr std::string_view kEnds[] = {"Guid", "Uid", "Id", "ID", "Token", "Name", "Filename", "Hash", "_id", "_name", "_token"};
    for (size_t i = 0; i < std::size(kEnds); ++i)
        if (name.size() > kEnds[i].size() && name.ends_with(kEnds[i])) return static_cast<int>(i) + 20;
    return 0;
}

std::shared_ptr<StructCompare> compare_structs(std::shared_ptr<const std::vector<uint8_t>> left, std::shared_ptr<const std::vector<uint8_t>> right,
                                               std::shared_ptr<const nlohmann::json> tpl, std::string& error, CompareProgress* progress) {
    error.clear();
    auto out = std::make_shared<StructCompare>();
    out->left = ParsedFile::open(left, tpl, error);
    if (out->left) out->right = ParsedFile::open(right, tpl, error);
    if (!out->left || !out->right) return nullptr;
    out->bytes_differ = *left != *right;
    // The rows read the files again, a few at a time: this pair is used up by the compare.
    const std::shared_ptr<ParsedFile> a = ParsedFile::open(left, tpl, error), b = ParsedFile::open(right, tpl, error);
    if (!a || !b) return nullptr;
    Budget budget;
    budget.progress = progress;
    try {
        Comparer comparer(*a, *b, budget);
        out->root = comparer.root();
        out->unknown = comparer.unknown();
    } catch (const Stopped&) {
        return nullptr;
    }
    out->too_big = budget.too_big;
    out->cut = budget.cut;
    budget.done(1);
    return out;
}

// ----------------------------------------------------------------- rows --

FieldRows::FieldRows(std::shared_ptr<StructCompare> compare) : c_(std::move(compare)) { start(); }

void FieldRows::set_changes_only(bool on) {
    if (on == changes_only_) return;
    changes_only_ = on;
    start();
}

FieldRows::Row FieldRows::top() const {
    Row root;
    root.state = c_->root.state;
    root.depth = -1;
    root.left = c_->left->root();
    root.right = c_->right->root();
    root.diff = &c_->root;
    return root;
}

void FieldRows::start() {
    rows_ = below(top(), 0);
    constexpr size_t kOpen = 300;   // more rows than this are opened by hand
    for (size_t i = 0; i < rows_.size() && rows_.size() < kOpen; ++i)
        if (holds_change(rows_[i])) open(i);
}

bool FieldRows::is_change(const Row& r) const {
    if (r.kind != Row::Kind::Pair || r.state == FieldState::Equal || r.inner) return false;
    return r.state != FieldState::Changed || !r.diff || r.diff->children.empty() || r.moved;
}

bool FieldRows::holds_change(const Row& r) const {
    return r.kind == Row::Kind::Pair && r.opens && r.diff && !r.diff->children.empty();
}

std::vector<FieldRows::Row> FieldRows::below(const Row& p, size_t from) const {
    std::vector<Row> out;
    const auto make = [&](uint32_t l, uint32_t r, FieldState state, const FieldDiff* diff) {
        Row w;
        w.state = state;
        w.depth = p.depth + 1;
        w.left_at = l, w.right_at = r;
        if (l != FieldDiff::kNone && p.left) w.left = c_->left->childAt(*p.left, l);
        if (r != FieldDiff::kNone && p.right) w.right = c_->right->childAt(*p.right, r);
        w.diff = diff;
        w.moved = diff && diff->moved;
        w.fields = diff ? diff->fields : 0;
        w.differ = diff ? diff->differ : state == FieldState::Equal ? 0 : 1;
        w.opens = ((w.left && !w.left->isLeaf()) || (w.right && !w.right->isLeaf())) && !(diff && diff->cut && diff->children.empty());
        return w;
    };
    // The last row of a list with more in it.
    const auto more = [&](size_t next, size_t all, bool inner) {
        Row w;
        w.kind = Row::Kind::More;
        w.depth = p.depth + 1;
        w.count = all - next;
        w.from = next;
        w.inner = inner;
        return w;
    };

    if (p.kind == Row::Kind::Pair && p.diff && !p.diff->children.empty()) {
        // One row for a pair; for a run, one for each unless they are equal.
        const auto rows_of = [&](const FieldDiff& c) -> size_t {
            if (c.state != FieldState::Equal) return c.run;
            return changes_only_ ? 0 : c.run > 3 ? 1 : c.run;
        };
        size_t all = 0;
        for (const FieldDiff& c : p.diff->children) all += rows_of(c);
        size_t at = 0;
        for (const FieldDiff& c : p.diff->children) {
            const size_t n = rows_of(c);
            for (size_t i = from > at ? from - at : 0; i < n && out.size() < kStep; ++i) {
                const auto place = [i](uint32_t first) { return first == FieldDiff::kNone ? first : first + static_cast<uint32_t>(i); };
                if (c.state != FieldState::Equal || c.run <= 3) {
                    out.push_back(make(place(c.left), place(c.right), c.state, c.run == 1 ? &c : nullptr));
                    continue;
                }
                Row w;
                w.kind = Row::Kind::Equal;
                w.depth = p.depth + 1;
                w.opens = true;
                w.count = c.run;
                w.fields = c.fields;
                w.left_at = c.left, w.right_at = c.right;
                w.left = p.left, w.right = p.right;
                out.push_back(std::move(w));
            }
            at += n;
            if (out.size() >= kStep) break;
        }
        if (from + out.size() < all) out.push_back(more(from + out.size(), all, false));
        return out;
    }

    // Below something equal, or something one side lacks: all of it has one state.
    const bool fold = p.kind == Row::Kind::Equal;
    const size_t nl = p.left ? p.left->childCount() : 0, nr = p.right ? p.right->childCount() : 0;
    const size_t all = fold ? static_cast<size_t>(p.count) : std::max(nl, nr);
    FieldState state = fold ? FieldState::Equal : p.state;
    if (state == FieldState::Changed) state = nl && nr ? FieldState::Equal : nl ? FieldState::OnlyLeft : FieldState::OnlyRight;
    for (size_t i = from; i < all && out.size() < kStep; ++i) {
        const uint32_t n = static_cast<uint32_t>(i);
        Row w = make(fold ? p.left_at + n : i < nl ? n : FieldDiff::kNone, fold ? p.right_at + n : i < nr ? n : FieldDiff::kNone, state, nullptr);
        w.inner = true;
        w.differ = 0;
        out.push_back(std::move(w));
    }
    if (from + out.size() < all) out.push_back(more(from + out.size(), all, true));
    return out;
}

void FieldRows::open(size_t at) {
    if (at >= rows_.size() || !rows_[at].opens || rows_[at].open) return;
    rows_[at].open = true;
    std::vector<Row> more = below(rows_[at], 0);
    rows_.insert(rows_.begin() + static_cast<ptrdiff_t>(at) + 1, std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
}

void FieldRows::close(size_t at) {
    rows_[at].open = false;
    size_t end = at + 1;
    while (end < rows_.size() && rows_[end].depth > rows_[at].depth) ++end;
    rows_.erase(rows_.begin() + static_cast<ptrdiff_t>(at) + 1, rows_.begin() + static_cast<ptrdiff_t>(end));
}

void FieldRows::toggle(size_t at) {
    if (at >= rows_.size()) return;
    if (rows_[at].kind != Row::Kind::More) return rows_[at].open ? close(at) : open(at);
    // The row it belongs to makes the next step.
    size_t parent = at;
    while (parent > 0 && rows_[parent].depth >= rows_[at].depth) --parent;
    std::vector<Row> next = below(rows_[parent].depth < rows_[at].depth ? rows_[parent] : top(), rows_[at].from);
    rows_.erase(rows_.begin() + static_cast<ptrdiff_t>(at));
    rows_.insert(rows_.begin() + static_cast<ptrdiff_t>(at), std::make_move_iterator(next.begin()), std::make_move_iterator(next.end()));
}

int FieldRows::next_change(int at) {
    size_t i = 0;
    if (at >= 0 && static_cast<size_t>(at) < rows_.size()) {
        i = static_cast<size_t>(at);
        if (holds_change(rows_[i])) open(i);
        ++i;
    }
    while (i < rows_.size()) {
        if (is_change(rows_[i])) return static_cast<int>(i);
        if (rows_[i].kind == Row::Kind::More && !rows_[i].inner) {
            toggle(i);
            continue;
        }
        if (holds_change(rows_[i])) open(i);
        ++i;
    }
    return -1;
}

int FieldRows::previous_change(int at) {
    size_t i = at < 0 ? rows_.size() : std::min(static_cast<size_t>(at), rows_.size());
    while (i-- > 0) {
        const size_t before = rows_.size();
        const bool more = rows_[i].kind == Row::Kind::More && !rows_[i].inner;
        if (more) toggle(i);
        else if (holds_change(rows_[i])) open(i);
        if (rows_.size() != before || more) {
            i += rows_.size() - before + 1;   // from the end of what is new
            continue;
        }
        if (is_change(rows_[i])) return static_cast<int>(i);
    }
    return -1;
}

FieldRows::Text FieldRows::text(size_t at) const {
    Text t;
    const Row& r = rows_[at];
    if (r.kind == Row::Kind::Equal) {
        t.name = number(r.count) + " equal";
        return t;
    }
    if (r.kind == Row::Kind::More) {
        t.name = "Show " + number(std::min<uint64_t>(r.count, kStep)) + " more of " + number(r.count);
        return t;
    }
    if (!r.left && !r.right) return t;
    t.name = name_of(r.left.get(), r.right.get());
    t.type = (r.left ? r.left : r.right)->typeName;
    std::tie(t.left, t.right) = values_of(*c_, r.left.get(), r.right.get(), r.state == FieldState::Changed);
    if (r.moved) t.note = "moved";
    else if (r.opens && r.differ && r.fields > 1)
        t.note = is_change(r) ? number(r.fields) + " fields" : number(r.differ) + " of " + number(r.fields) + " differ";
    return t;
}

// ------------------------------------------------------------- the list --

namespace {

void list_below(StructCompare& c, const FieldDiff& d, ParsedNode* a, ParsedNode* b, const std::string& path, size_t most, std::vector<FieldChange>& out) {
    for (const FieldDiff& x : d.children) {
        if (x.state == FieldState::Equal) continue;
        for (uint32_t i = 0; i < x.run; ++i) {
            if (out.size() >= most) return;
            const ParsedNodePtr l = x.left != kNone && a ? c.left->childAt(*a, x.left + i) : nullptr;
            const ParsedNodePtr r = x.right != kNone && b ? c.right->childAt(*b, x.right + i) : nullptr;
            if (!l && !r) continue;
            const std::string here = (path.empty() ? "" : path + " / ") + name_of(l.get(), r.get());
            const bool version = l && r && l->typeName == "chunk" && l->name != r->name;
            if (x.children.empty() || x.moved || version) {
                FieldChange f;
                f.path = here;
                f.type = (l ? l : r)->typeName;
                f.state = x.state;
                f.moved = x.moved;
                std::tie(f.left, f.right) = values_of(c, l.get(), r.get(), true);
                f.fields = x.run == 1 && x.children.empty() ? x.differ : 1;
                out.push_back(std::move(f));
            }
            if (!x.children.empty()) list_below(c, x, l.get(), r.get(), here, most, out);
        }
    }
}

} // namespace

std::vector<FieldChange> list_changes(StructCompare& c, size_t most) {
    std::vector<FieldChange> out;
    list_below(c, c.root, c.left->root().get(), c.right->root().get(), {}, most, out);
    return out;
}

} // namespace castlemist::extract
