/// @file
/// @brief The rules of the filters by what a file is (fact_filter.h).

#include "castlemist/db/fact_filter.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <numeric>

namespace castlemist::db {
namespace {

using enum FactKind;

constexpr FactDef kDefs[] = {
    {Fact::Triangles, Number, FactGroup::Model, "triangles", "Triangles", "", 50000},
    {Fact::Vertices, Number, FactGroup::Model, "vertices", "Vertices", "", 50000},
    {Fact::Size, Number, FactGroup::Model, "size", "Longest side", "m", 10},
    {Fact::Parts, Number, FactGroup::Model, "parts", "Parts", "", 10},
    {Fact::Materials, Number, FactGroup::Model, "materials", "Materials", "", 5},
    {Fact::Clips, Number, FactGroup::Model, "clips", "Clips in the file", "", 1},
    {Fact::Bones, Number, FactGroup::Model, "bones", "Bones", "", 50},
    {Fact::HasClips, YesNo, FactGroup::Model, "has-clips", "Has clips", "", 1},
    {Fact::HasEffects, YesNo, FactGroup::Model, "effects", "Has effects", "", 1},
    {Fact::HasGlow, YesNo, FactGroup::Model, "glow", "Has parts that glow", "", 1},
    {Fact::HasRig, YesNo, FactGroup::Model, "rig", "Has a skeleton", "", 1},
    {Fact::HasShapes, YesNo, FactGroup::Model, "shapes", "Has blend shapes", "", 1},
    {Fact::LongSide, Number, FactGroup::Picture, "long-side", "Longer side", "px", 2048},
    {Fact::Width, Number, FactGroup::Picture, "width", "Width", "px", 2048},
    {Fact::Height, Number, FactGroup::Picture, "height", "Height", "px", 2048},
    {Fact::Format, Choice, FactGroup::Picture, "format", "Format", "", 0},
    {Fact::FileSize, Number, FactGroup::Any, "file-size", "File size", "KB", 1024},
};
static_assert(std::size(kDefs) == kFacts);

constexpr float kUnreadFact = std::numeric_limits<float>::quiet_NaN();
constexpr float kNoFact = -1;
constexpr double kMetresPerInch = 0.0254;   // a game unit is an inch (docs/research/gw2-world-frame.md)
constexpr uint32_t kLostRig = UINT32_MAX;

size_t at(Fact f) { return static_cast<size_t>(f); }

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool same_word(std::string_view a, std::string_view b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

} // namespace

std::span<const FactDef> fact_defs() { return kDefs; }
const FactDef& fact_def(Fact f) { return kDefs[at(f)]; }

const FactDef* fact_by_key(std::string_view key) {
    for (const FactDef& d : kDefs)
        if (same_word(d.key, key)) return &d;
    return nullptr;
}

std::optional<double> read_fact_number(std::string_view text) {
    text = trim(text);
    // Groups of three behind a comma or a space are one number; a comma before any other
    // count of digits is a decimal one.
    std::string plain;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c != ',' && c != ' ') {
            plain += c;
            continue;
        }
        size_t digits = 0;
        while (i + 1 + digits < text.size() && std::isdigit(static_cast<unsigned char>(text[i + 1 + digits]))) ++digits;
        const bool before = i > 0 && std::isdigit(static_cast<unsigned char>(text[i - 1]));
        const bool whole = plain.find('.') == std::string::npos;
        if (!before || !whole || digits == 0) return std::nullopt;
        if (digits == 3) continue;
        if (c == ' ' || text.find(',') != i || text.find(',', i + 1) != std::string_view::npos) return std::nullopt;
        plain += '.';
    }
    if (plain.empty() || !std::isdigit(static_cast<unsigned char>(plain.front()))) return std::nullopt;
    double v = 0;
    const auto r = std::from_chars(plain.data(), plain.data() + plain.size(), v, std::chars_format::fixed);
    if (r.ec != std::errc{} || r.ptr != plain.data() + plain.size() || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::string fact_number_text(double value) {
    char b[64];
    std::snprintf(b, sizeof b, "%.2f", value);
    std::string s = b;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    const size_t dot = s.find('.');
    for (size_t i = dot == std::string::npos ? s.size() : dot; i > 3; i -= 3) s.insert(i - 3, ",");
    return s;
}

std::string fact_value_text(Fact f, double value) {
    const FactDef& d = fact_def(f);
    if (d.kind == YesNo) return value > 0 ? "yes" : "no";
    std::string s = fact_number_text(value);
    if (*d.unit) s += std::string(" ") + d.unit;
    return s;
}

std::string fact_filter_text(const FactFilter& f) {
    const FactDef& d = fact_def(f.fact);
    std::string s = std::string(d.label) + ": ";
    if (d.kind == Choice) return s + f.choice;
    if (d.kind == Number) s += f.op == FactOp::AtMost ? "at most " : f.op == FactOp::AtLeast ? "at least " : "";
    return s + fact_value_text(f.fact, f.value);
}

// ---- the table

int32_t& FactTable::slot(uint32_t base_id) {
    if (base_id >= slot_.size()) slot_.resize(static_cast<size_t>(base_id) + 1 + base_id / 2);
    return slot_[base_id];
}

void FactTable::add_model(uint32_t base_id, const ModelFactsClue& m, uint32_t rig_file, uint32_t rig_base) {
    int32_t& s = slot(base_id);
    if (s) return;
    auto& f = model_.emplace_back();
    s = static_cast<int32_t>(model_.size());
    model_base_.push_back(base_id);
    // The rig has the bones when the file names another one: finish() looks there.
    rig_base_.push_back(rig_file ? (rig_base ? rig_base : kLostRig) : 0);
    const auto number = [](int64_t n) { return n < 0 ? kUnreadFact : static_cast<float>(n); };
    const auto yes = [](int64_t n) { return n < 0 ? kUnreadFact : n > 0 ? 1.0f : 0.0f; };
    // A file without a mesh has no triangles to count. That is not 0 of them.
    const auto of_meshes = [&](float v) { return m.meshes == 0 ? kNoFact : m.meshes < 0 ? kUnreadFact : v; };
    f[at(Fact::Triangles)] = of_meshes(number(m.triangles));
    f[at(Fact::Vertices)] = of_meshes(number(m.vertices));
    const bool sized = m.size[0] >= 0 && m.size[1] >= 0 && m.size[2] >= 0;
    f[at(Fact::Size)] = of_meshes(sized ? static_cast<float>(std::max({m.size[0], m.size[1], m.size[2]}) * kMetresPerInch)
                                        : kUnreadFact);
    f[at(Fact::Parts)] = of_meshes(number(m.meshes));
    f[at(Fact::HasGlow)] = of_meshes(yes(m.glow));
    f[at(Fact::HasShapes)] = of_meshes(yes(m.shapes));
    f[at(Fact::Materials)] = number(m.materials);
    f[at(Fact::Clips)] = number(m.clips);
    f[at(Fact::HasClips)] = m.imports > 0 ? 1.0f : m.clips > 0 ? 1.0f : m.imports < 0 ? kUnreadFact : yes(m.clips);
    const auto [least, most] = std::minmax({m.particles, m.lights, m.streaks, m.lightning});
    f[at(Fact::HasEffects)] = most > 0 ? 1.0f : yes(least);
    f[at(Fact::Bones)] = number(m.bones);
    f[at(Fact::HasRig)] = kUnreadFact;   // finish()
}

void FactTable::finish() {
    // The own bones first: a rig that names another rig gives what it has itself.
    std::vector<float> bones(model_.size());
    for (size_t i = 0; i < model_.size(); ++i) {
        const uint32_t rig = rig_base_[i];
        float n = model_[i][at(Fact::Bones)];
        if (rig == kLostRig) {
            n = kUnreadFact;
        } else if (rig) {
            const int32_t s = rig < slot_.size() ? slot_[rig] : 0;
            n = s > 0 ? model_[static_cast<size_t>(s) - 1][at(Fact::Bones)] : kUnreadFact;
        }
        bones[i] = n;
    }
    for (size_t i = 0; i < model_.size(); ++i) {
        model_[i][at(Fact::Bones)] = bones[i];
        // Nearly every prop hangs on one bone, which is a place and not a skeleton.
        model_[i][at(Fact::HasRig)] = std::isnan(bones[i]) ? kUnreadFact : bones[i] > 1 ? 1.0f : 0.0f;
        rig_base_[i] = 0;
    }
}

void FactTable::add_picture(uint32_t base_id, uint32_t width, uint32_t height, const std::string& format) {
    int32_t& s = slot(base_id);
    if (s) return;
    Picture p;
    p.width = static_cast<uint16_t>(std::min(width, 65535u));
    p.height = static_cast<uint16_t>(std::min(height, 65535u));
    size_t k = static_cast<size_t>(std::find(format_.begin(), format_.end(), format) - format_.begin());
    if (k == format_.size()) {
        format_.push_back(format);
        format_count_.push_back(0);
    }
    ++format_count_[k];
    p.format = static_cast<uint16_t>(k);
    picture_.push_back(p);
    s = -static_cast<int32_t>(picture_.size());
}

FactTable::Value FactTable::value(Fact f, uint32_t base_id, uint64_t size) const {
    if (f == Fact::FileSize) return {State::Has, static_cast<double>(size) / 1024};
    const int32_t s = base_id < slot_.size() ? slot_[base_id] : 0;
    if (at(f) < kModelFacts) {
        if (s <= 0) return {};
        const float v = model_[static_cast<size_t>(s) - 1][at(f)];
        if (std::isnan(v)) return {State::Unread, 0};
        return v < 0 ? Value{} : Value{State::Has, v};
    }
    if (s >= 0) return {};
    const Picture& p = picture_[static_cast<size_t>(-static_cast<int64_t>(s)) - 1];
    if (f == Fact::Format) return format_[p.format].empty() ? Value{State::Unread, 0} : Value{State::Has, double(p.format)};
    if (!p.width || !p.height) return {State::Unread, 0};
    return {State::Has, double(f == Fact::Width ? p.width : f == Fact::Height ? p.height : std::max(p.width, p.height))};
}

std::vector<std::pair<std::string, size_t>> FactTable::formats() const {
    std::vector<std::pair<std::string, size_t>> out;
    for (size_t i = 0; i < format_.size(); ++i)
        if (!format_[i].empty()) out.emplace_back(format_[i], format_count_[i]);
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    return out;
}

std::shared_ptr<const FactTable> load_fact_table(std::string* why) {
    auto t = std::make_shared<FactTable>();
    const auto models = load_model_facts([&](uint32_t base, const ModelFactsClue& f, uint32_t rig_file, uint32_t rig_base) {
        t->add_model(base, f, rig_file, rig_base);
    });
    const auto pictures = load_picture_facts([&](uint32_t base, uint32_t w, uint32_t h, const std::string& format) {
        t->add_picture(base, w, h, format);
    });
    for (const FactsAnswer a : {models, pictures}) {
        if (a == FactsAnswer::Ok || a == FactsAnswer::OldIndex) continue;
        if (why) *why = a == FactsAnswer::NoIndex ? "There is no index yet." : "The index could not be read.";
        return nullptr;
    }
    t->finish();
    t->has_models = models == FactsAnswer::Ok;
    t->has_pictures = pictures == FactsAnswer::Ok;
    return t;
}

// ---- the rules

FactMatch fact_match(const FactTable& t, std::span<const FactFilter> filters, uint32_t base_id, uint64_t size) {
    bool unread = false;
    for (const FactFilter& f : filters) {
        const FactTable::Value v = t.value(f.fact, base_id, size);
        if (v.state == FactTable::State::DoesNotApply) return FactMatch::No;
        if (v.state == FactTable::State::Unread) {
            unread = true;
            continue;
        }
        bool fits = false;
        if (fact_def(f.fact).kind == Choice) fits = same_word(t.format_name(static_cast<size_t>(v.number)), f.choice);
        else if (f.op == FactOp::AtLeast) fits = v.number >= f.value;
        else if (f.op == FactOp::AtMost) fits = v.number <= f.value;
        else fits = v.number == f.value;
        if (!fits) return FactMatch::No;
    }
    return unread ? FactMatch::Unread : FactMatch::Yes;
}

bool facts_ready(const FactTable& t, std::span<const FactFilter> filters) {
    return std::all_of(filters.begin(), filters.end(), [&](const FactFilter& f) { return t.has(fact_def(f.fact).group); });
}

std::string unread_text(size_t count, std::span<const FactFilter> filters) {
    if (!count) return {};
    const char* what = "file";
    for (const FactFilter& f : filters)
        if (const FactGroup g = fact_def(f.fact).group; g != FactGroup::Any) what = g == FactGroup::Model ? "model" : "picture";
    return fact_number_text(static_cast<double>(count)) + " " + what + (count == 1 ? "" : "s") + " could not be read.";
}

std::optional<std::vector<FactFilter>> parse_fact_filters(std::string_view text, std::string& error) {
    std::vector<FactFilter> out;
    const auto fail = [&](const std::string& s) {
        error = s;
        return std::nullopt;
    };
    while (!trim(text).empty()) {
        // A comma ends a filter; one inside a number has a digit behind it.
        size_t end = 0;
        while (end < text.size() &&
               (text[end] != ',' || (end + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[end + 1])))))
            ++end;
        const std::string_view one = trim(text.substr(0, end));
        text.remove_prefix(std::min(text.size(), end + 1));
        if (one.empty()) continue;
        const size_t op = one.find_first_of("<>=");
        if (op == std::string_view::npos) return fail("\"" + std::string(one) + "\" needs >=, <= or =");
        const FactDef* d = fact_by_key(trim(one.substr(0, op)));
        if (!d) {
            std::string all;
            for (const FactDef& x : kDefs) all += std::string(all.empty() ? "" : ", ") + x.key;
            return fail("\"" + std::string(trim(one.substr(0, op))) + "\" is no fact; the facts are " + all);
        }
        const bool equal = one[op] == '=';
        const bool two = !equal && op + 1 < one.size() && one[op + 1] == '=';
        const std::string_view value = trim(one.substr(op + (two ? 2 : 1)));
        FactFilter f;
        f.fact = d->fact;
        f.op = FactOp::Is;
        if (d->kind != Number) {
            if (!equal) return fail(std::string(d->key) + " takes =");
            if (d->kind == Choice) {
                if (value.empty()) return fail("format= needs a format");
                f.choice = value;
            } else if (same_word(value, "yes") || same_word(value, "no")) {
                f.value = same_word(value, "yes");
            } else {
                return fail(std::string(d->key) + " is yes or no");
            }
        } else {
            if (!equal && !two) return fail(std::string(d->key) + " takes >=, <= or =");
            const auto n = read_fact_number(value);
            if (!n) return fail("\"" + std::string(value) + "\" is no number");
            f.value = *n;
            if (!equal) f.op = one[op] == '>' ? FactOp::AtLeast : FactOp::AtMost;
        }
        out.push_back(std::move(f));
    }
    return out;
}

} // namespace castlemist::db
