/// @file
/// @brief Tools > Builds behind the shell's window (castlemist/ui/shell_builds.h).

#include "castlemist/ui/shell_builds.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/tool_worker.h"

#include <algorithm>
#include <exception>
#include <iterator>

namespace castlemist::ui::shell {

namespace {

constexpr UINT_PTR kWatchTimer = 1;
constexpr UINT kWatchMs = 1000;
constexpr int kReadJob = 1;
constexpr size_t kPicturesAtOnce = 12, kMostUndo = 200;

/// Builds made for this window: a ranger, a revenant and an elementalist, so that pets, legends and
/// the four elements are all to be seen.
constexpr const char* kExamples[] = {
    "[&DQQIOSAmNy15AHkApQGlAawBrAG1ALUA7QDtAC89FSsAAAAAAAAAAAAAAAACIwAyAAA=]",
    "[&DQkDOQ8aNDncEdwRBhIGEisSKxLUEdQRyhHKEQECAgMGEisS1BEGEisS1BEDWQBaAAUAAA==]",
    "[&DQYfOSU2MBsXARcBTgFOAcsAywCQAJAAlwAAAAAAAAAAAAAAAAAAAAAAAAADWQBWAGcAAA==]",
};

uint64_t web_key(BuildTool::Thing t) { return uint64_t(t.kind) << 32 | t.id; }

} // namespace

struct BuildTool::Impl {
    ToolWorker facts, pictures;
};

BuildTool::BuildTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->facts.on_timer = [this](UINT_PTR id) {
        if (id != kWatchTimer) return;
        impl_->facts.set_timer(kWatchTimer, kWatchMs);
        if (host_.archive() != archive_) read();
    };
}
BuildTool::~BuildTool() = default;

void BuildTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void BuildTool::start() {
    impl_->facts.set_timer(kWatchTimer, kWatchMs);
    read();
}

void BuildTool::read() {
    archive_ = host_.archive();
    const unsigned generation = ++generation_;
    data_.reset();
    asked_.clear();
    waiting_.clear();
    read_ = false;
    reading_ = !host_.dat_path().empty();
    emit(Archive | Build | Detail | Status);
    if (!reading_) return;
    impl_->facts.post(kReadJob, host_.dat_path(), [this, read = host_.read, generation](Gw2Dat* dat) -> ToolWorker::Done {
        std::shared_ptr<const Data> got;
        try {
            got = read(dat);
        } catch (const std::exception&) {   // as if there were none: empty_text() says so
        }
        return [this, got, generation] {
            if (generation != generation_) return;
            reading_ = false;
            read_ = true;
            data_ = got;
            if (!build_) example();
            else if (detail_.thing.kind == Thing::Kind::None) show_first();
            else show(detail_.thing);
            emit(Build | Detail | Status);
        };
    });
}

// ------------------------------------------------------------- the pictures --

void BuildTool::want(uint32_t file, int side) {
    if (!file || host_.dat_path().empty() || !asked_.insert(sized_key(file, side)).second) return;
    waiting_.push_back(sized_key(file, side));
    next_pictures();
}

void BuildTool::next_pictures() {
    if (drawing_ || waiting_.empty()) return;
    const size_t n = std::min(kPicturesAtOnce, waiting_.size());
    std::vector<uint64_t> now(waiting_.begin(), waiting_.begin() + static_cast<ptrdiff_t>(n));
    waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<ptrdiff_t>(n));
    drawing_ = true;
    impl_->pictures.post(0, host_.dat_path(), [this, now = std::move(now), picture = host_.picture, generation = generation_](Gw2Dat* dat) -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::pair<uint64_t, Picture>>>();
        for (const uint64_t key : now) {
            Picture p;
            try {
                p = picture(dat, file_of_key(key), side_of_key(key));
            } catch (const std::exception&) {   // it stays without one
            }
            out->emplace_back(key, std::move(p));
        }
        return [this, out, generation] {
            drawing_ = false;
            if (generation == generation_ && on_picture)
                for (const auto& [key, p] : *out) on_picture(file_of_key(key), side_of_key(key), p);
            next_pictures();
            if (!drawing_) emit(Status);
        };
    });
}

// ----------------------------------------------------------------- the link --

std::string BuildTool::link() const { return build_ ? chat::encode_build(*build_) : std::string(); }

void BuildTool::take(build::Pasted p, bool pasted) {
    wrong_ = std::move(p.wrong);
    if (!p.build) return emit(Status);
    if (build_ == p.build) return emit(Status | (pasted ? Field : 0));
    if (build_) before_.push_back(*build_);
    build_ = std::move(p.build);
    changing_ = false;   // someone else's build: a click shows, it does not change
    place_ = {};
    show_first();
    emit(Build | Detail | Status | (pasted ? Field : 0));
}
void BuildTool::type(const std::string& text) { take(build::read_pasted(text), false); }
void BuildTool::paste(const std::string& text) {
    build::Pasted p = build::read_pasted(text);
    if (!p.build && p.wrong.empty()) p.wrong = "There is no text to paste. Copy a build link first.";
    take(std::move(p), true);
}
void BuildTool::example() { take(build::read_pasted(kExamples[example_++ % std::size(kExamples)]), true); }

std::string BuildTool::doubt() const {
    if (!build_ || !ready()) return {};
    const std::vector<std::string> all = build::problems(data_->book, *build_);
    if (all.empty()) return {};
    return all.front() + (all.size() > 1 ? " And " + std::to_string(all.size() - 1) + " more." : "");
}

// ------------------------------------------------------------ what is on show --

std::string BuildTool::title() const {
    if (!build_) return {};
    const char* name = chat::profession_name(build_->profession);
    std::string out = name ? name : "Unknown profession";
    if (ready())
        for (const Link::Spec& s : build_->specs)
            if (const build::Spec* spec = data_->book.spec(s.id); spec && spec->elite) out += ", " + build::Names::of(data_->names.specs, s.id).name;
    return out;
}

std::vector<BuildTool::Profession> BuildTool::professions() const {
    std::vector<Profession> out;
    for (uint8_t p = 1; p <= 9; ++p)
        out.push_back({p, chat::profession_name(p), build::profession_pictures(p).small, build_ && build_->profession == p});
    return out;
}

/// The frame is around what the details are of; while a place is being filled, around that place
/// alone: the same skill can be on both bars.
void BuildTool::mark(Cell& cell) const {
    const bool filling = changing_ && place_.kind != Place::Kind::None && place_.kind != Place::Kind::Weapon;
    if (filling) cell.picked = cell.place == place_;
    else cell.picked = cell.thing.kind != Thing::Kind::None && cell.thing == detail_.thing;
}

BuildTool::Cell BuildTool::skill_cell(uint32_t skill, std::string label) const {
    Cell out;
    out.label = std::move(label);
    if (!skill || !data_) return out;
    const build::Named& n = build::Names::of(data_->names.skills, skill);
    out.name = n.name.empty() ? "Skill " + std::to_string(skill) : n.name;
    out.icon = n.icon;
    out.thing = {Thing::Kind::Skill, skill};
    out.on = true;
    mark(out);
    return out;
}

BuildTool::Cell BuildTool::companion_cell(size_t at) const {
    Cell out;
    const uint8_t id = build_->companion(at);
    if (id && data_ && build_->profession == Link::kRevenant) {
        if (const chat::Legend* l = chat::legend(id)) {
            out = skill_cell(l->skill, {});
            out.name = l->name;
        } else {
            out.name = "Legend " + std::to_string(id);
        }
    } else if (id && data_) {
        const build::Named& n = build::Names::of(data_->names.pets, id);
        out.name = n.name.empty() ? "Pet " + std::to_string(id) : n.name;
        out.icon = n.icon;
        out.thing = {Thing::Kind::Pet, id};
        out.on = true;
    }
    out.place = {Place::Kind::Companion, static_cast<uint8_t>(at), at > 1};
    mark(out);
    return out;
}

BuildTool::Cell BuildTool::spec_cell(const Data& data, uint8_t spec) {
    Cell out;
    if (!spec) return out;
    const build::Named& n = build::Names::of(data.names.specs, spec);
    out.name = n.name.empty() ? "Specialization " + std::to_string(spec) : n.name;
    out.icon = n.icon;
    out.thing = {Thing::Kind::Spec, spec};
    out.on = true;
    return out;
}

std::vector<BuildTool::SpecLine> BuildTool::spec_lines(const Data& data, const Link& build) {
    std::vector<SpecLine> out(3);
    for (size_t i = 0; i < 3; ++i) {
        const Link::Spec& from = build.specs[i];
        SpecLine& line = out[i];
        line.spec = spec_cell(data, from.id);
        line.spec.place = {Place::Kind::Spec, static_cast<uint8_t>(i), false};
        line.name = line.spec.name;
        const build::Spec* s = data.book.spec(from.id);
        if (!s) continue;
        line.background = s->background;
        line.elite = s->elite;
        const auto trait = [&](uint32_t id, bool on) {
            const build::Named& n = build::Names::of(data.names.traits, id);
            Cell c;
            c.name = n.name;
            c.icon = n.icon;
            c.thing = {Thing::Kind::Trait, id};
            c.on = on;
            return c;
        };
        for (const uint32_t t : s->minors) line.minors.push_back(trait(t, true));
        for (size_t t = 0; t < s->majors.size(); ++t) line.majors.push_back(trait(s->majors[t], from.picks[t / 3] == t % 3 + 1));
    }
    return out;
}

std::vector<BuildTool::SpecLine> BuildTool::lines() const {
    if (!build_ || !data_) return std::vector<SpecLine>(3);
    std::vector<SpecLine> out = spec_lines(*data_, *build_);
    for (SpecLine& line : out) {
        mark(line.spec);
        for (auto* cells : {&line.minors, &line.majors})
            for (Cell& c : *cells) mark(c);
    }
    return out;
}

BuildTool::Group BuildTool::skill_group(bool water, bool resting) const {
    const Link& b = *build_;
    const bool revenant = b.profession == Link::kRevenant;
    const size_t legend_at = (water ? 2 : 0) + (resting ? 1 : 0);
    const uint8_t legend = revenant ? b.companion(legend_at) : uint8_t(0);
    Group out;
    out.title = water ? "Skills under water" : "Skills";
    if (revenant) {
        const chat::Legend* l = chat::legend(legend);
        out.title = l ? l->name + std::string(water ? ", under water" : "") : water ? "No legend under water" : "No legend";
    }
    for (size_t slot = 0; slot < build::kSlots; ++slot) {
        uint16_t palette = b.skills[2 * slot + water];
        if (resting && slot >= 1 && slot <= 3) palette = b.inactive((water ? 3 : 0) + slot - 1);
        const build::Skill* s = palette && (!revenant || legend) ? data_->book.skill(palette, b.profession, legend) : nullptr;
        Cell c = skill_cell(s ? s->skill : 0, build::slot_name(slot));
        if (palette && !s && (!revenant || legend)) c.name = "Unknown skill " + std::to_string(palette);
        // Of a legend at rest nothing can be changed here: it takes a change of the two.
        if (!resting) c.place = {Place::Kind::Skill, static_cast<uint8_t>(slot), water};
        mark(c);
        out.cells.push_back(std::move(c));
    }
    return out;
}

BuildTool::Group BuildTool::companion_group(bool water) const {
    Group out;
    out.title = std::string(build_->profession == Link::kRanger ? "Pets" : "Legends") + (water ? " under water" : "");
    for (size_t i = 0; i < 2; ++i) out.cells.push_back(companion_cell(i + (water ? 2 : 0)));
    return out;
}

BuildTool::Group BuildTool::weapon_group(size_t at) const {
    const uint16_t weapon = build_->weapons[at];
    Group out;
    const char* name = chat::weapon_name(weapon);
    out.title = name ? name : "Weapon " + std::to_string(weapon);
    out.weapon = static_cast<int>(at);
    // A trident has skills under water alone.
    std::vector<build::WeaponRow> rows = build::weapon_rows(data_->book, *build_, weapon);
    if (rows.empty()) rows = build::weapon_rows(data_->book, *build_, weapon, true);
    // A weapon for one hand has only its own places, the same ones in every row.
    std::vector<size_t> slots;
    for (size_t slot = 0; slot < build::kSlots; ++slot)
        if (std::ranges::any_of(rows, [&](const build::WeaponRow& r) { return r.skills[slot] != 0; })) slots.push_back(slot);
    out.cols = std::max<size_t>(1, slots.size());
    for (const build::WeaponRow& row : rows)
        for (const size_t slot : slots) {
            const std::string element = build::element_name(row.element);
            out.cells.push_back(skill_cell(row.skills[slot], (element.empty() ? "Skill" : element) + " " + std::to_string(slot + 1)));
            out.cells.back().blank = !row.skills[slot];
        }
    if (rows.empty()) out.note = "This profession has no skills with it.";
    return out;
}

std::vector<BuildTool::Group> BuildTool::groups() const {
    std::vector<Group> out;
    if (!build_ || !ready()) return out;
    const bool revenant = build_->profession == Link::kRevenant;
    if (revenant || build_->profession == Link::kRanger)
        for (const bool water : {false, true}) out.push_back(companion_group(water));
    for (const bool resting : {false, true})
        for (const bool water : {false, true})
            if (!resting || revenant) out.push_back(skill_group(water, resting));
    for (size_t i = 0; i < build_->weapons.size(); ++i) out.push_back(weapon_group(i));
    if (build_->weapons.empty()) {
        Group none;
        none.title = "Weapons";
        none.note = build_->lists ? "None in the link." : "Links from before June 2023 name none.";
        out.push_back(std::move(none));
    }
    if (!build_->variants.empty()) {
        Group own;
        own.title = "Weapon skills chosen by hand";
        for (const uint32_t s : build_->variants) own.cells.push_back(skill_cell(s, {}));
        out.push_back(std::move(own));
    }
    return out;
}

// --------------------------------------------------------------- making one --

void BuildTool::set_build(const Link& b) {
    if (build_ == b) return;
    if (build_) before_.push_back(*build_);
    if (before_.size() > kMostUndo) before_.erase(before_.begin());
    build_ = b;
    wrong_.clear();
    emit(Build | Detail | Status | Field);
}

void BuildTool::change(bool on) {
    if (on == changing_) return;
    changing_ = on;
    emit(Build | Detail);
}

void BuildTool::start_new(uint8_t profession) {
    if (!ready() || !chat::profession_name(profession)) return;
    changing_ = true;
    place_ = {Place::Kind::Spec, 0, false};   // the first thing to choose
    detail_ = {};
    ++detail_gen_;
    set_build(build::new_build(data_->book, profession));
    emit(Build | Detail);
}

void BuildTool::undo() {
    if (before_.empty()) return;
    build_ = before_.back();
    before_.pop_back();
    wrong_.clear();
    if (place_.kind == Place::Kind::Companion && build_->profession != Link::kRanger && build_->profession != Link::kRevenant) place_ = {};
    emit(Build | Detail | Status | Field);
}

// ------------------------------------------------------------------- clicks --

void BuildTool::show_first() {
    detail_ = {};
    ++detail_gen_;
    if (!build_ || !ready()) return;
    for (const Group& g : groups())
        for (const Cell& c : g.cells)
            if (c.thing.kind == Thing::Kind::Skill && c.place.kind == Place::Kind::Skill) return show(c.thing);
    for (const SpecLine& l : lines())
        if (l.spec.thing.kind != Thing::Kind::None) return show(l.spec.thing);
}

void BuildTool::show(const Thing& thing) {
    const unsigned generation = ++detail_gen_;
    detail_ = {};
    if (!ready()) {
        detail_.thing = thing;   // told once the files are read
        return;
    }
    const build::Names& names = data_->names;
    About& d = detail_;
    d.thing = thing;
    const build::Named* n = nullptr;
    switch (thing.kind) {
    case Thing::Kind::None: return;
    case Thing::Kind::Skill:
        n = &build::Names::of(names.skills, thing.id);
        d.kind = "Skill";
        d.can_watch = true;
        d.wiki = {WikiKind::Skill, thing.id, n->name};
        break;
    case Thing::Kind::Trait:
        n = &build::Names::of(names.traits, thing.id);
        d.kind = "Trait";
        d.wiki = {WikiKind::Trait, thing.id, n->name};
        break;
    case Thing::Kind::Spec: {
        n = &build::Names::of(names.specs, thing.id);
        const build::Spec* s = data_->book.spec(static_cast<uint8_t>(thing.id));
        d.kind = s && s->elite ? "Elite specialization" : "Specialization";
        break;
    }
    case Thing::Kind::Pet: {
        n = &build::Names::of(names.pets, thing.id);
        const build::Pet* p = data_->book.pet(static_cast<uint8_t>(thing.id));
        d.kind = !p ? "Pet" : p->land && p->water ? "Pet, on land and under water" : p->water ? "Pet, under water" : "Pet, on land";
        d.wiki = {WikiKind::Creature, 0, n->name};
        break;
    }
    }
    d.title = n->name;
    d.icon = n->icon;
    d.text = n->about;
    if (!n->text_locked) return;
    if (const auto it = web_.find(web_key(thing)); it != web_.end()) {
        d.web = it->second;
        return;
    }
    d.web = "Asking the game's web API for its description...";
    impl_->facts.run([this, thing, generation, ask = host_.web_text]() -> ToolWorker::Done {
        const WebAnswer got = ask(thing.kind == Thing::Kind::Trait, thing.id);
        return [this, thing, generation, got] {
            if (!got.text.empty()) web_[web_key(thing)] = got.text;
            if (generation != detail_gen_) return;
            detail_.web = got.text.empty() ? got.error : got.text;
            emit(Detail | Status);
        };
    });
}

std::optional<cschema::ContentObjectId> BuildTool::detail_object() const {
    if (!ready()) return std::nullopt;
    const Thing& t = detail_.thing;
    if (t.kind != Thing::Kind::Skill && t.kind != Thing::Kind::Trait) return std::nullopt;
    const auto& at = t.kind == Thing::Kind::Skill ? data_->book.skill_at : data_->book.trait_at;
    const auto it = at.find(t.id);
    return it == at.end() ? std::nullopt : std::optional(it->second.at);
}

void BuildTool::click(const Cell& cell) {
    if (cell.thing.kind != Thing::Kind::None) show(cell.thing);
    place_ = cell.place;
    emit(Build | Detail | Status);
}

void BuildTool::click_trait(size_t line, size_t at, bool minor) {
    const std::vector<SpecLine> all = lines();
    if (line >= all.size()) return;
    const std::vector<Cell>& cells = minor ? all[line].minors : all[line].majors;
    if (at >= cells.size()) return;
    show(cells[at].thing);
    place_ = {};
    if (changing_ && !minor) set_build(build::with_trait(*build_, line, at / 3, at % 3));
    emit(Build | Detail | Status);
}

void BuildTool::remove_weapon(int at) {
    if (!changing_ || !build_ || !ready() || at < 0 || static_cast<size_t>(at) >= build_->weapons.size()) return;
    set_build(build::with_weapon(data_->book, *build_, build_->weapons[static_cast<size_t>(at)]));
}

void BuildTool::pick_weapons() {
    if (!build_ || !ready()) return;
    changing_ = true;
    place_ = {Place::Kind::Weapon, 0, false};
    emit(Build | Detail);
}

void BuildTool::watch() {
    if (detail_.can_watch && host_.watch) host_.watch(detail_.thing.id);
}

std::string BuildTool::choices_title() const {
    if (!changing_ || !build_) return {};
    switch (place_.kind) {
    case Place::Kind::None: return {};
    case Place::Kind::Spec: return "Specialization " + std::to_string(place_.at + 1);
    case Place::Kind::Skill: {
        const std::string slot = std::string(build::slot_name(place_.at)) + (place_.water ? ", under water" : "");
        // Healing and elite skills of a revenant are its legend's, and so is an empty place.
        const bool with_legend = build_->profession == Link::kRevenant && (place_.at < 1 || place_.at > 3 || !build_->skills[2 * place_.at + place_.water]);
        return with_legend ? slot + ": comes with the legend" : slot;
    }
    case Place::Kind::Companion:
        return std::string(build_->profession == Link::kRanger ? "Pet " : "Legend ") + std::to_string(place_.at % 2 + 1) + (place_.water ? ", under water" : "");
    case Place::Kind::Weapon: return "Weapons in the link, up to " + std::to_string(Link::kMostWeapons);
    }
    return {};
}

std::vector<BuildTool::Choice> BuildTool::choices() const {
    std::vector<Choice> out;
    if (!changing_ || !build_ || !ready()) return out;
    const build::Book& book = data_->book;
    const Link& b = *build_;
    const auto spec_name = [&](uint8_t spec) { return spec ? build::Names::of(data_->names.specs, spec).name : std::string(); };
    const auto skill = [&](const build::Skill& s, bool on) {
        const Cell c = skill_cell(s.skill, {});
        out.push_back({c.name, s.race ? "Race skill" : s.legend ? std::string() : spec_name(s.spec), c.icon, on, s.palette, c.thing});
    };
    switch (place_.kind) {
    case Place::Kind::None: break;
    case Place::Kind::Spec: {
        if (place_.at > 2) break;
        const uint8_t now = b.specs[place_.at].id;
        if (now) out.push_back({"Nothing", "Empties the line", 0, false, 0, {}});
        for (const uint8_t id : build::specs_for(book, b, place_.at)) {
            const Cell c = spec_cell(*data_, id);
            const auto there = std::ranges::find(b.specs, id, &Link::Spec::id);
            std::string note = book.spec(id)->elite ? "Elite" : "";
            if (there != b.specs.end() && id != now) note = "In line " + std::to_string(there - b.specs.begin() + 1);
            out.push_back({c.name, std::move(note), c.icon, id == now, id, c.thing});
        }
        break;
    }
    case Place::Kind::Skill: {
        const uint16_t now = b.skills[2 * place_.at + place_.water];
        if (b.profession == Link::kRevenant) {
            // Its legend brings the skills; the three utilities can change places.
            if (place_.at < 1 || place_.at > 3 || !now) break;
            std::array<uint16_t, 3> bar{};
            for (size_t i = 0; i < 3; ++i) bar[i] = b.skills[2 * (i + 1) + place_.water];
            std::ranges::sort(bar);
            for (const uint16_t p : bar)
                if (const build::Skill* s = book.skill(p, b.profession, b.companion(place_.water ? 2 : 0))) skill(*s, p == now);
            break;
        }
        if (now) out.push_back({"Nothing", "Empties the place", 0, false, 0, {}});
        const build::Skill* mine = book.skill(now, b.profession);
        for (const build::Skill* s : build::skills_for(book, b, place_.at, place_.water)) skill(*s, mine && mine->skill == s->skill);
        break;
    }
    case Place::Kind::Companion:
        if (b.profession == Link::kRevenant) {
            for (const uint8_t l : build::legends_for(book, b)) {
                const Cell c = skill_cell(chat::legend(l)->skill, {});
                out.push_back({chat::legend(l)->name, spec_name(build::legend_spec(book, l)), c.icon, b.companion(place_.at) == l, l, c.thing});
            }
            break;
        }
        if (b.companion(place_.at)) out.push_back({"Nothing", "Empties the place", 0, false, 0, {}});
        for (const build::Pet* p : build::pets_for(book, place_.water)) {
            const build::Named& n = build::Names::of(data_->names.pets, p->id);
            out.push_back({n.name, {}, n.icon, b.companion(place_.at) == p->id, p->id, {Thing::Kind::Pet, p->id}});
        }
        break;
    case Place::Kind::Weapon:
        for (const uint16_t w : build::weapons_for(book, b.profession)) {
            uint32_t icon = 0;
            for (const build::WeaponRow& row : build::weapon_rows(book, b, w))
                for (const uint32_t s : row.skills)
                    if (s && !icon) icon = build::Names::of(data_->names.skills, s).icon;
            out.push_back({chat::weapon_name(w), {}, icon, std::ranges::find(b.weapons, w) != b.weapons.end(), w, {}});
        }
        break;
    }
    return out;
}

void BuildTool::choose(uint32_t value) {
    const std::vector<Choice> all = choices();
    const auto it = std::ranges::find(all, value, &Choice::value);
    if (it == all.end()) return;
    const build::Book& book = data_->book;
    const Link& b = *build_;
    if (it->thing.kind != Thing::Kind::None) show(it->thing);
    switch (place_.kind) {
    case Place::Kind::None: break;
    case Place::Kind::Spec: set_build(build::with_spec(book, b, place_.at, static_cast<uint8_t>(value))); break;
    case Place::Kind::Skill: set_build(build::with_skill(book, b, place_.at, place_.water, static_cast<uint16_t>(value))); break;
    case Place::Kind::Companion:
        set_build(b.profession == Link::kRevenant ? build::with_legend(book, b, place_.at, static_cast<uint8_t>(value))
                                                  : build::with_pet(book, b, place_.at, static_cast<uint8_t>(value)));
        break;
    case Place::Kind::Weapon: set_build(build::with_weapon(book, b, static_cast<uint16_t>(value))); break;
    }
    emit(Build | Detail | Status);
}

// ---------------------------------------------------------------- the rest --

std::string BuildTool::status() const {
    if (reading_) return "Reading your game files...";
    if (!ready()) return {};
    const bool web = web_.contains(web_key(detail_.thing));
    return web ? "Names and numbers: your game files. This description: the game's web API." : "Names, texts and numbers: your game files.";
}

std::string BuildTool::empty_text() const {
    if (reading_) return "Reading your game files...";
    if (!read_) return needs_dat();
    if (!ready()) return "Your game files could not be read.";
    return {};
}

} // namespace castlemist::ui::shell
