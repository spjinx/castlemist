/// @file
/// @brief The game's skill bar in the Skill preview, in words (castlemist/ui/bar_page.h).

#include "castlemist/ui/bar_page.h"

#include <algorithm>
#include <charconv>

#include "castlemist/ui/shell_skills.h"
#include "detail/app_state.h"

namespace castlemist::ui::shell {

namespace fx = castlemist::skillfx;
namespace st = castlemist::skillfx::bar_state;

namespace {

constexpr uint32_t kStealth = 13017;
constexpr const char* kElementNames[] = {"Fire", "Water", "Air", "Earth"};
constexpr const char* kFullBars[] = {"One bar", "Two bars", "Three bars"};

void choose(BarBox& box, uint32_t id) {
    const auto at = std::ranges::find(box.rows, id, &BarNamed::id);
    box.current = at == box.rows.end() ? -1 : static_cast<int>(at - box.rows.begin());
    if (box.current >= 0) at->on = true;
}

BarBox weapon_box(const std::vector<uint8_t>& types, uint8_t now) {
    BarBox box;
    for (const uint8_t t : types)
        if (const SkillWeapon* w = skill_weapon(t)) box.rows.push_back({t, w->name});
    std::ranges::sort(box.rows, {}, &BarNamed::name);
    choose(box, now);
    return box;
}

std::array<uint32_t, kBarPlaces> places(const fx::BarView& v) {
    std::array<uint32_t, kBarPlaces> out{};
    std::ranges::copy(v.weapon, out.begin());
    std::ranges::copy(v.picks, out.begin() + kBarPicks);
    std::ranges::copy(v.keys, out.begin() + kBarKeys);
    return out;
}

/// A name the makers gave a boon for themselves ("Impale Self Buff").
bool inside_name(const std::string& s) {
    return s.empty() || s.ends_with(" Buff") || s.ends_with(" Toggle") || s.ends_with(" Summoned");
}

} // namespace

const char* bar_key(int place) {
    static constexpr const char* kKeys[kBarPlaces] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "F1", "F2", "F3", "F4", "F5"};
    return place >= 0 && place < kBarPlaces ? kKeys[place] : "";
}

std::string longest_word(const std::string& name) {
    std::string best;
    size_t most = 0;
    for (size_t at = 0; at < name.size();) {
        const size_t end = std::min(name.find(' ', at), name.size());
        size_t letters = 0;
        for (size_t i = at; i < end; ++i) {
            const auto c = static_cast<unsigned char>(name[i]);
            if (c >= 0xE3 && c < 0xF0) return {};   // Chinese, Japanese, Korean
            letters += (c & 0xC0) != 0x80;
        }
        if (letters > most) most = letters, best = name.substr(at, end - at);
        at = end + 1;
    }
    return best;
}

uint8_t bar_pick_place(int place) {
    return place == kBarPicks ? fx::bar_place::kHeal : place == kBarKeys - 1 ? fx::bar_place::kElite : fx::bar_place::kUtility;
}

BarPage bar_page(const fx::SkillBars& bars, const fx::BarSetup& setup, const fx::SkillBook& book,
                 const std::function<std::string(uint32_t)>& skill_name, const std::function<std::string(uint32_t)>& text) {
    BarPage p;
    p.setup = setup;
    const auto named = [&](uint32_t id) {
        std::string n = skill_name(id);
        return n.empty() ? "Skill " + std::to_string(id) : n;
    };
    const auto now = places(bars.view(setup));
    fx::BarSetup plain = setup;
    plain.form = 0;
    const auto before_form = setup.form ? places(bars.view(plain)) : now;
    for (size_t i = 0; i < now.size(); ++i) {
        BarButton& b = p.buttons[i];
        if (!(b.skill = now[i])) continue;
        b.name = named(b.skill);
        const fx::BookSkill* s = book.find(b.skill);
        b.playable = s && (s->sequence[0] || s->sequence[1] || !s->parts.empty());
        b.on = setup.form ? before_form[i] == setup.form   // it may show the skill that leaves it
                          : i >= kBarKeys && setup.state && bars.state_skill(setup, setup.state) == b.skill;
        fx::BarSetup next = setup;
        b.changes = bars.step(next, b.skill);
    }

    p.specs.rows.push_back({0, "None"});
    for (const fx::BarSpec& s : bars.specs)
        if (s.elite && s.profession == setup.profession) {
            const std::string n = text(s.name);
            p.specs.rows.push_back({s.id, n.empty() ? "Specialization " + std::to_string(s.id) : n});
        }
    choose(p.specs, setup.spec);
    p.main = weapon_box(bars.weapons(setup, false), setup.main);
    p.off = weapon_box(bars.weapons(setup, true), setup.off);

    // A state is worth a box only when it changes something here.
    const std::vector<uint8_t> states = bars.states(setup);
    const bool differs = std::ranges::any_of(states, [&](uint8_t v) {
        fx::BarSetup t = setup;
        t.state = v;
        return places(bars.view(t)) != now;
    });
    if (differs) {
        const auto name_of = [&](uint8_t v) -> std::string {
            if (v >= st::kFire && v <= st::kEarth) return kElementNames[v - st::kFire];
            if (v >= st::kAdrenaline && v < st::kAdrenaline + 3) return kFullBars[v - st::kAdrenaline];
            if (const uint32_t skill = bars.state_skill(setup, v)) return named(skill);
            return "None";
        };
        for (const uint8_t v : states) p.states.rows.push_back({v, name_of(v)});
        p.state_title = states.front() == st::kFire ? "Element" : states.front() >= st::kLegend ? "Legend" : "Adrenaline";
        if (setup.second) {
            p.second_title = p.state_title == "Legend" ? "Other legend" : "Other element";
            p.seconds.rows = p.states.rows;
            if (p.state_title == "Legend") std::erase_if(p.seconds.rows, [&](const BarNamed& n) { return n.id == setup.state; });
            choose(p.seconds, setup.second);
        }
        choose(p.states, setup.state);
    }

    if (const std::vector<uint32_t> forms = bars.forms_of(setup); !forms.empty()) {
        p.forms.rows.push_back({0, "None"});
        for (const uint32_t f : forms) p.forms.rows.push_back({f, named(f)});
        choose(p.forms, setup.form);
    }
    if (setup.pet) {
        for (const fx::BarPet& pet : bars.pets) {
            const std::string n = text(pet.name);
            p.pets.rows.push_back({pet.id, n.empty() ? "Pet " + std::to_string(pet.id) : n});
        }
        std::ranges::sort(p.pets.rows, {}, &BarNamed::name);
        choose(p.pets, setup.pet);
    }

    // A boon without a name, or with one that means nothing to a player, is called by the skill it brings.
    struct Brings {
        uint32_t boon;
        std::string name, skill;
        std::array<uint32_t, kBarPlaces> view;
    };
    std::vector<Brings> all;
    for (const uint32_t id : bars.buffs(setup)) {
        Brings b{id, {}, {}, {}};
        fx::BarSetup with = setup, without = setup;
        std::erase(without.buffs, id);
        with.buffs = without.buffs;
        with.buffs.push_back(id);
        const auto before = places(bars.view(without));
        b.view = places(bars.view(with));
        for (size_t i = 0; i < before.size() && b.skill.empty(); ++i)
            if (b.view[i] && b.view[i] != before[i]) b.skill = named(b.view[i]);
        if (const auto t = bars.boon_names.find(id); t != bars.boon_names.end()) b.name = text(t->second);
        if (inside_name(b.name)) b.name = b.skill;
        if (!b.name.empty()) all.push_back(std::move(b));
    }
    for (const Brings& b : all) {
        const bool on = std::ranges::find(setup.buffs, b.boon) != setup.buffs.end();
        const auto same = [&](const Brings& o) { return o.name == b.name; };
        const bool twin = std::ranges::any_of(all, [&](const Brings& o) { return same(o) && o.boon < b.boon && o.view == b.view; });
        if (twin && !on) continue;
        const bool alone = std::ranges::count_if(all, [&](const Brings& o) { return same(o) && o.view != b.view; }) == 0;
        p.boons.push_back({b.boon, alone || b.skill.empty() || b.skill == b.name ? b.name : b.name + ": " + b.skill, on});
    }
    std::ranges::sort(p.boons, [](const BarNamed& a, const BarNamed& b) {
        return (a.id != kStealth) != (b.id != kStealth) ? a.id == kStealth : lower_text(a.name) < lower_text(b.name);
    });
    return p;
}

std::string bar_to_text(const BarKept& kept) {
    std::string out = kept.open ? "open=1" : "open=0";
    if (!kept.chosen) return out;
    const fx::BarSetup& s = kept.setup;
    const auto word = [&](const char* name, uint32_t v) { out += std::string(" ") + name + "=" + std::to_string(v); };
    const auto list = [&](const char* name, const std::vector<uint32_t>& all) {
        out += std::string(" ") + name + "=";
        for (size_t i = 0; i < all.size(); ++i) out += (i ? "," : "") + std::to_string(all[i]);
    };
    word("profession", s.profession), word("spec", s.spec), word("water", s.in_water);
    word("main", s.main), word("off", s.off), word("state", s.state), word("second", s.second), word("pet", s.pet);
    std::vector<uint32_t> lines, skins;
    for (const auto& l : s.lines) lines.insert(lines.end(), {l.id, l.picks[0], l.picks[1], l.picks[2]});
    for (const auto& [weapon, skin] : kept.skins) skins.insert(skins.end(), {static_cast<uint32_t>(weapon), skin});
    list("lines", lines), list("picks", {s.picks.begin(), s.picks.end()});
    if (!skins.empty()) list("skins", skins);
    return out;
}

BarKept bar_from_text(std::string_view text) {
    BarKept out;
    fx::BarSetup& s = out.setup;
    while (!text.empty()) {
        const std::string_view word = text.substr(0, text.find(' '));
        text.remove_prefix(std::min(text.size(), word.size() + 1));
        const size_t eq = word.find('=');
        if (eq == std::string_view::npos) continue;
        std::vector<uint32_t> all;
        bool good = true;
        for (std::string_view rest = word.substr(eq + 1); good && !rest.empty();) {
            const std::string_view one = rest.substr(0, rest.find(','));
            uint32_t v = 0;
            const auto end = std::from_chars(one.data(), one.data() + one.size(), v);
            good = end.ec == std::errc() && end.ptr == one.data() + one.size();
            all.push_back(v);
            rest.remove_prefix(std::min(rest.size(), one.size() + 1));
        }
        if (!good || all.empty()) continue;
        const std::string_view name = word.substr(0, eq);
        const uint32_t v = all.front();
        const auto small = [&](uint8_t& to) { if (v < 256) to = static_cast<uint8_t>(v); };
        if (name == "open") out.open = v == 1;
        else if (name == "profession") {
            if (v >= 1 && v <= 9) s.profession = static_cast<uint8_t>(v), out.chosen = true;
        } else if (name == "spec") small(s.spec);
        else if (name == "water") s.in_water = v == 1;
        else if (name == "main") small(s.main);
        else if (name == "off") small(s.off);
        else if (name == "state") small(s.state);
        else if (name == "second") small(s.second);
        else if (name == "pet") s.pet = v;
        else if (name == "lines") {
            for (size_t i = 0; i < s.lines.size() && 4 * i + 3 < all.size(); ++i)
                if (all[4 * i] < 256) {
                    s.lines[i].id = static_cast<uint8_t>(all[4 * i]);
                    for (size_t c = 0; c < 3; ++c) s.lines[i].picks[c] = static_cast<uint8_t>(all[4 * i + 1 + c] <= 3 ? all[4 * i + 1 + c] : 0);
                }
        } else if (name == "picks") {
            for (size_t i = 0; i < s.picks.size() && i < all.size(); ++i) s.picks[i] = all[i];
        } else if (name == "skins") {
            for (size_t i = 0; i + 1 < all.size(); i += 2)
                if (all[i] < 512) out.skins[static_cast<int>(all[i])] = all[i + 1];
        }
    }
    if (!out.chosen) s = {}, out.skins.clear();
    return out;
}

std::vector<BarPickRow> bar_pick_rows(const fx::SkillBars& bars, const fx::BarSetup& setup, int place, const std::function<std::string(uint32_t)>& skill_name) {
    std::vector<BarPickRow> out;
    if (place < kBarPicks || place >= kBarKeys) return out;
    for (const auto& [bar, skill] : bars.choices(setup, bar_pick_place(place))) {
        BarPickRow r{bar, skill, skill_name(skill)};
        if (r.name.empty()) r.name = "Skill " + std::to_string(skill);
        const auto pick = std::ranges::find_if(bars.picks, [&, b = bar](const fx::BarPick& p) { return p.bar == b && p.profession == setup.profession; });
        r.race = pick != bars.picks.end() && pick->race;
        r.now = setup.picks[static_cast<size_t>(place - kBarPicks)] == bar;
        out.push_back(std::move(r));
    }
    std::ranges::sort(out, [](const BarPickRow& a, const BarPickRow& b) { return a.race != b.race ? b.race : lower_text(a.name) < lower_text(b.name); });
    return out;
}

} // namespace castlemist::ui::shell
