#include "castlemist/format/face_sliders.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>
#include <set>

#include "castlemist/format/content_schema.h"

namespace castlemist::face {
namespace {

struct TextName {
    uint32_t id;
    const char* text;
};
constexpr TextName kTexts[] = {
#include "face_slider_names.inc"
};

std::string text_of(uint32_t id) {
    const auto it = std::lower_bound(std::begin(kTexts), std::end(kTexts), id,
                                     [](const TextName& t, uint32_t want) { return t.id < want; });
    return it != std::end(kTexts) && it->id == id ? it->text : std::string();
}

// A token64 as words, for a slider whose text a later game build changed.
std::string words(uint64_t token) {
    std::string s;
    for (token &= (uint64_t{1} << 60) - 1; token; token >>= 5) {
        const auto c = static_cast<char>(token & 31);
        s += c >= 1 && c <= 26 ? static_cast<char>('a' + c - 1) : ' ';
    }
    if (!s.empty() && s[0] >= 'a') s[0] = static_cast<char>(s[0] - 'a' + 'A');
    return s;
}

// Names that say nothing without their group. The game shows them under it.
constexpr const char* kShort[] = {"Openness", "Tips", "Height", "Length", "Bridge Width", "Bridge Height", "Upper Fullness", "Lower Fullness"};

std::string full_name(const std::string& label, std::string group) {
    if (std::find(std::begin(kShort), std::end(kShort), label) == std::end(kShort) || group.empty()) return label;
    if (group.back() == 's') group.pop_back();
    return group + ' ' + label;
}

struct Old {
    const char* name;
    std::vector<uint64_t> tokens;
};
const std::vector<Old>& old_names() {
    static const std::vector<Old> k = {
        {"Cheeks", {name_token("cheeks"), name_token("cheeksout")}},
        {"Jaw Width", {name_token("jaw"), name_token("jawwidth")}},
        {"Chin Length", {name_token("chin"), name_token("chinup")}},
        {"Head Width", {name_token("head width"), name_token("headwidth")}},
        {"Head Size", {name_token("head size"), name_token("headsize")}},
        {"Upper Lip Fullness", {name_token("lipshifull")}},
        {"Lower Lip Fullness", {name_token("lipslofull")}},
        {"Mouth Width", {name_token("lipswidth")}},
        {"Nose Bridge Width", {name_token("nosehiw")}},
        {"Nose Width at Base", {name_token("noselow")}},
        {"Nose Bridge Height", {name_token("nosehih")}},
        {"Nose Height", {name_token("noseloh")}},
        {"Nose Length", {name_token("noselength")}},
        {"Eyebrow Placement", {name_token("browup")}},
        {"Eyebrow Angle", {name_token("browangle")}},
        {"Brow Size", {name_token("brow"), name_token("browwidth")}},
        {"Iris Size", {name_token("eyessize")}},
        {"Eyelid Shape", {name_token("eyesup")}},
        {"Eye Openness", {name_token("eyesopen")}},
        {"Eye Width", {name_token("eyeswidth")}},
        {"Eye Size", {name_token("eyesscale"), name_token("eyesbig")}},
    };
    return k;
}

// The records' offsets count from the start of the pack's content.
struct Data {
    std::span<const uint8_t> d;
    template <class T>
    T at(size_t p) const {
        T v{};
        if (p <= d.size() && sizeof v <= d.size() - p) std::memcpy(&v, d.data() + p, sizeof v);
        return v;
    }
    uint32_t u32(size_t p) const { return at<uint32_t>(p); }
    uint64_t u64(size_t p) const { return at<uint64_t>(p); }
    /// {u64 offset, u64 count} at `p`: the list when all of it is there, else nothing.
    std::pair<size_t, size_t> list(size_t p, size_t stride, size_t most) const {
        const uint64_t first = u64(p), n = u64(p + 8);
        if (!first || !n || n > most || first > d.size() || n * stride > d.size() - first) return {0, 0};
        return {static_cast<size_t>(first), static_cast<size_t>(n)};
    }
};

// The numbers of a look a record comes with: a string "appearanceV0='5,0,4,...'". Empty when it is none.
std::vector<unsigned> look_numbers(const std::wstring& look) {
    const size_t at = look.find(L"appearanceV0='");
    if (at == std::wstring::npos) return {};
    std::vector<unsigned> n{0};
    for (size_t i = at + 14; i < look.size() && n.size() < 46; ++i) {
        if (look[i] == L',') n.push_back(0);
        else if (look[i] >= L'0' && look[i] <= L'9' && n.back() < 1000) n.back() = n.back() * 10 + static_cast<unsigned>(look[i] - L'0');
        else break;
    }
    return n;
}

// Number 27 is the race and 29 the sex.
std::string race_of(const std::vector<unsigned>& n) {
    static constexpr const char* kRaces[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    if (n.size() < 30 || n[27] > 4 || n[29] > 1) return {};
    return std::string(kRaces[n[27]]) + (n[29] ? "Female" : "Male");
}

std::optional<Slider> read_slider(const Data& c, size_t option, const std::string& group) {
    if (c.u32(option + 8) != 2) return std::nullopt;   // the control's kind: 2 is a slider
    const size_t p = c.u64(option + 16);
    if (!p || p > c.d.size() || c.d.size() - p < 48) return std::nullopt;
    Slider s;
    s.steps = c.u32(p);
    s.option = c.u32(option);
    s.low = c.at<float>(p + 12);
    s.high = c.at<float>(p + 16);
    s.region = c.u64(p + 24);
    s.negative = c.u64(p + 32);
    s.positive = c.u64(p + 40);
    if (!s.region && !s.negative) return std::nullopt;   // body height, glow
    if (!s.steps || !std::isfinite(s.low) || !std::isfinite(s.high) || std::fabs(s.low) > 4 || std::fabs(s.high) > 4 || s.low >= s.high)
        return std::nullopt;
    s.group = group;
    s.label = text_of(c.u32(option + 4));
    if (s.label.empty()) s.label = words(s.region ? s.region : s.negative);
    s.name = full_name(s.label, group);
    return s;
}

// `left`: how many more groups to read. A damaged record can point back at itself.
void read_groups(const Data& c, size_t list_at, int depth, int& left, SliderSet& out) {
    const auto [first, n] = c.list(list_at, 48, 64);
    for (size_t i = 0; i < n && left-- > 0; ++i) {
        const size_t g = first + 48 * i;
        const std::string group = text_of(c.u32(g + 32));
        const auto [options, count] = c.list(g + 8, 24, 64);
        for (size_t k = 0; k < count && out.sliders.size() < 256; ++k)
            if (std::optional<Slider> s = read_slider(c, options + 24 * k, group)) {
                const std::string base = s->name;
                for (int more = 2; out.find(s->name); ++more) s->name = base + ' ' + std::to_string(more);
                out.sliders.push_back(std::move(*s));
            }
        if (const uint64_t children = c.u64(g + 24); children && depth < 4 && children < c.d.size())
            read_groups(c, static_cast<size_t>(children) + 8, depth + 1, left, out);
    }
}

} // namespace

const Slider* SliderSet::find(std::string_view name) const {
    for (const Slider& s : sliders)
        if (s.name == name) return &s;
    return nullptr;
}

std::vector<SliderSet> parse_slider_sets(std::span<const uint8_t> bytes) {
    std::vector<SliderSet> out;
    const std::optional<cschema::ContentPack> pack = cschema::parse_content_pack(bytes);
    if (!pack) return out;
    const Data c{pack->content};
    for (const cschema::IndexEntry& e : pack->index_entries) {
        if (e.type != kSliderContentType || e.offset > c.d.size() || c.d.size() - e.offset < 0x98) continue;
        SliderSet set;
        const auto [looks, n_looks] = c.list(e.offset + 0x78, 24, 256);
        for (size_t i = 0; i < n_looks; ++i) {
            const uint32_t s = c.u32(looks + 24 * i);
            if (s >= pack->strings.size()) continue;
            const std::vector<unsigned> n = look_numbers(pack->strings[s]);
            if (set.race.empty()) set.race = race_of(n);
            std::array<uint8_t, 45> look{};
            if (n.size() != look.size() || *std::max_element(n.begin(), n.end()) > 255) continue;
            std::copy(n.begin(), n.end(), look.begin());
            set.looks.push_back(look);
        }
        if (set.race.empty()) continue;
        const auto [faces, n_faces] = c.list(e.offset + 0x38, 32, 1024);
        for (size_t i = 0; i < n_faces; ++i) set.faces.push_back(c.u64(faces + 32 * i + 8));
        const auto [bodies, n_bodies] = c.list(e.offset + 0x28, 48, 256);
        for (size_t i = 0; i < n_bodies; ++i) {
            const size_t row = bodies + 48 * i;
            Body b;
            if (const uint32_t s = c.u32(row); s < pack->strings.size())
                for (const wchar_t w : pack->strings[s]) b.name += w < 128 ? static_cast<char>(w) : '?';
            b.number = c.u32(row + 16);
            b.skin_style = c.u32(row + 40);
            set.bodies.push_back(std::move(b));
        }
        int left = 1024;
        read_groups(c, e.offset + 0x68, 0, left, set);
        if (!set.sliders.empty()) out.push_back(std::move(set));
    }
    return out;
}

bool known_slider_name(std::string_view name) {
    static const std::set<std::string, std::less<>> names = [] {
        std::set<std::string, std::less<>> n;
        for (const TextName& t : kTexts) {
            n.insert(t.text);
            for (const char* group : {"Eyes", "Ears", "Nose", "Mouth"}) n.insert(full_name(t.text, group));
        }
        for (const Old& o : old_names()) n.insert(o.name);
        return n;
    }();
    return names.contains(name);
}

std::map<std::string, float> match_sliders(const SliderSet& set, const std::map<std::string, float>& saved,
                                           std::vector<std::string>* unknown) {
    std::map<std::string, float> out;
    std::vector<std::pair<std::string, float>> older;
    for (const auto& [name, value] : saved)
        if (set.find(name)) out[name] = value;
        else older.emplace_back(name, value);
    for (const auto& [name, value] : older) {
        const Slider* to = nullptr;
        for (const Old& o : old_names())
            if (name == o.name)
                for (const Slider& s : set.sliders)
                    for (const uint64_t t : o.tokens)
                        if (!to && (s.region == t || s.negative == t || s.positive == t)) to = &s;
        if (to) out.emplace(to->name, value);   // the game's own name goes before an old one
        else if (unknown) unknown->push_back(name);
    }
    return out;
}

} // namespace castlemist::face
