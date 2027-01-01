/// @file
/// @brief The skill bar of the Skill preview (castlemist/ui/shell_skills.h): what the player chose, what a click on a
///        place plays, and which weapon skins are in the hands. The words are bar_page.cpp.

#include "castlemist/ui/shell_skills.h"

#include "detail/app_state.h"

#include <algorithm>
#include <span>

namespace castlemist::ui::shell {

namespace ch = castlemist::character;
namespace fx = castlemist::skillfx;

namespace {

constexpr uint32_t kSkinType = 66;

bool playable(const fx::BookSkill* s) { return s && (s->sequence[0] || s->sequence[1] || !s->parts.empty()); }
/// A weapon of a kit or a form as a piece for the hand; none when the files name no model for it.
std::optional<ch::ManifestPiece> held_piece(const fx::BarHeld& held) {
    if (!held.model) return std::nullopt;
    ch::ManifestPiece p;
    p.slot = "WeaponA1";
    p.skin_id = held.skin;
    p.skin_type = "Weapon";
    p.file_ids = {held.model};
    p.status = ch::PieceStatus::Ok;
    return p;
}
/// Bows are held in the left hand.
bool bow(uint8_t type) { return type == 2 || type == 3; }

} // namespace

bool form_lacks_model(const fx::BarForm& form) {
    const auto lost = [](const fx::BarHeld& h) { return h.skin && !h.model && h.stance != 'u'; };   // u: empty hands are how it is held
    return lost(form.main) || lost(form.off);
}

void hold_form(StageOrder& o, const fx::BarForm& form) {
    o.main = held_piece(form.main);
    o.off = held_piece(form.off);
    o.main_left = form.main.left && !o.off;
    const fx::BarHeld& held = form.main.skin ? form.main : form.off;
    const SkillWeapon* kind = held.model ? skill_weapon(held.weapon) : nullptr;
    o.stance = held.stance ? held.stance : kind ? kind->stance : 'u';
    o.skin = 0;
    o.skins.clear();
}

std::optional<ch::ManifestPiece> SkillTool::own_weapon(const ch::CharacterManifest& worn, bool off_hand, int type) const {
    static constexpr const char* kMain[] = {"WeaponA1", "WeaponB1", "WeaponA2", "WeaponB2", "WeaponAquaticA", "WeaponAquaticB"};
    static constexpr const char* kOff[] = {"WeaponA2", "Shield", "WeaponB2", "WeaponA1", "WeaponB1"};
    for (const char* slot : off_hand ? std::span<const char* const>(kOff) : std::span<const char* const>(kMain))
        for (const ch::ManifestPiece& p : worn.pieces)
            if (p.slot == slot && !p.file_ids.empty() && host_.weapon_type(p.skin_id) == type) return p;
    return std::nullopt;
}

void SkillTool::open_bar() {
    if (page_) close_creature();
    if (comparing_) compare(false);
    bar_open_ = kept_.open = true;
    if (!bar_begun_) refresh_who();
    build_bar();
    keep_bar();
}

void SkillTool::close_bar(bool stays_closed) {
    bar_open_ = false;
    if (stays_closed) kept_.open = false, keep_bar();
    if (skill_ == kFiveShow || skill_ == kStandShow) end_own_show();
    from_bar_ = false;
    emit(Bar | Rows | Detail);
}

// What was chosen the last time, else as the character is, where one is open.
void SkillTool::begin_bar() {
    bar_begun_ = true;
    fx::BarSetup s;
    if (kept_.chosen) {
        s = kept_.setup;
        bar_skins_ = kept_.skins;
        // A skin the game does not have any more is the character's own again.
        std::erase_if(bar_skins_, [&](const auto& k) { return k.second != kPlainSkin && host_.weapon_type(k.second) != (k.first & 255); });
    } else {
        const auto at = static_cast<size_t>(who_);
        const ch::CharacterManifest* worn = at < people_.size() ? &people_[at].caster.manifest : nullptr;
        if (worn) {
            for (int p = 1; p <= 9; ++p)
                if (worn->profession == skill_profession(p)) s.profession = static_cast<uint8_t>(p);
            for (const bool off : {false, true})
                for (const ch::ManifestPiece& p : worn->pieces)
                    if (p.slot == (off ? "WeaponA2" : "WeaponA1"))
                        if (const int t = host_.weapon_type(p.skin_id); t >= 0) (off ? s.off : s.main) = static_cast<uint8_t>(t);
        }
    }
    bars_->settle(s);
    bar_setup_ = s;
}

void SkillTool::keep_bar() {
    if (bar_begun_) {
        kept_.chosen = true;
        kept_.setup = bar_setup_;
        kept_.setup.form = 0;
        kept_.setup.buffs.clear();
        kept_.skins = bar_skins_;
    }
    if (!host_.write_bar || !host_.read_bar) return;
    if (const std::string text = bar_to_text(kept_); text != host_.read_bar()) host_.write_bar(text);
}

void SkillTool::build_bar() {
    if (!bar_open_) return;
    if (!bars_ || !book_ || !list_) return emit(Bar);
    if (!bar_begun_ && !host_.map_ready()) return emit(Bar);   // what the character holds is the content map's
    if (!bar_begun_) begin_bar();
    bar_ = bar_page(*bars_, bar_setup_, *book_, [&](uint32_t id) { return host_.name(kSkillType, id); },
                    [&](uint32_t id) {
                        const auto it = bar_texts_.find(id);
                        return it == bar_texts_.end() ? std::string() : it->second;
                    });
    emit(Bar);
}

void SkillTool::set_bar_setup(fx::BarSetup s) {
    if (!bars_ || !bar_begun_) return;
    bars_->settle(s);
    if (s == bar_setup_) return emit(Bar);
    const uint32_t was = bar_setup_.form;
    bar_setup_ = std::move(s);
    build_bar();
    keep_bar();
    show_form(was);
}

const fx::BarForm* SkillTool::bar_form() const { return bars_ ? bars_->form(bar_play_.form) : nullptr; }

void SkillTool::show_form(uint32_t was) {
    if (bar_setup_.form == was || !bar_open_) return;
    // The skill that starts it, when that is something to see.
    if (bar_setup_.form && playable(book_->find(bar_setup_.form))) return play_from_bar(bar_setup_.form, 0);
    play_from_bar(kStandShow, 0);
}

std::string SkillTool::hands_note() const {
    const fx::BarForm* form = from_bar_ ? bar_form() : nullptr;
    if (!form || form->creature) return {};
    return form_lacks_model(*form) ? "The game files name no model for what it holds, so the hands stay empty." : "";
}

int SkillTool::bar_place() const {
    if (!from_bar_ || !bar_open_) return -1;
    if (skill_ == kFiveShow) {
        const auto s = show();
        const int n = s ? s->cast_at(clock_.at) : -1;
        return n >= 0 && static_cast<size_t>(n) < five_.size() ? five_[static_cast<size_t>(n)] : -1;
    }
    const auto fits = [&](int place) {
        const uint32_t there = bar_.buttons[static_cast<size_t>(place)].skill;
        if (!there || there == skill_ || !book_) return there == skill_;
        const std::vector<uint32_t> chain = book_->chain_of(there);
        return std::ranges::find(chain, skill_) != chain.end();
    };
    if (bar_place_ >= 0 && fits(bar_place_)) return bar_place_;
    for (int i = 0; i < kBarPlaces; ++i)
        if (fits(i)) return i;
    return -1;
}

void SkillTool::press_bar(int place) {
    if (!bar_open_ || !bars_ || !book_ || place < 0 || place >= kBarPlaces) return;
    const BarButton b = bar_.buttons[static_cast<size_t>(place)];
    if (!b.skill) return;
    uint32_t skill = b.skill;
    // Hit by hit: the next click goes on with the chain.
    if (const std::vector<uint32_t> chain = book_->chain_of(skill); !whole_chain_ && from_bar_ && place == bar_place_ && chain.size() > 1)
        if (const auto at = std::ranges::find(chain, skill_); at != chain.end()) skill = at + 1 != chain.end() ? at[1] : chain.front();
    fx::BarSetup s = bar_setup_;
    const uint32_t was = bar_setup_.form;
    if (bars_->step(s, b.skill)) {   // first: a kit is in the hands from its start
        bar_setup_ = std::move(s);
        build_bar();
        keep_bar();
    }
    if (playable(book_->find(skill))) play_from_bar(skill, place);
    else show_form(was);
}

void SkillTool::play_five() {
    if (!bar_open_ || !book_) return;
    five_.clear();
    for (int i = 0; i < kBarPicks; ++i)
        if (playable(book_->find(bar_.buttons[static_cast<size_t>(i)].skill))) five_.push_back(i);
    if (!five_.empty()) play_from_bar(kFiveShow, 0);
}

void SkillTool::play_from_bar(uint32_t skill, int place) {
    if (comparing_) compare(false);
    const fx::BarForm* form = bars_->form(bar_setup_.form);
    BarPlay p;
    p.place = place;
    p.form = form ? form->enter : 0;
    if (!(form && form->takes_hands())) p.main = bar_setup_.main, p.off = bar_setup_.off;
    p.water = bar_setup_.in_water;
    if (skill == kFiveShow)
        for (const int i : five_) p.skills.push_back(bar_.buttons[static_cast<size_t>(i)].skill);
    p.skins = {bar_skin(false), bar_skin(true)};
    const bool same = from_bar_ && skill == skill_ && p == bar_play_ && stage_;
    bar_place_ = place;
    if (same) {
        if (stage_->state().ready) replay();
        return emit(Bar);
    }
    bar_play_ = std::move(p);
    from_bar_ = true;
    skill_ = skill;
    creature_ = 0;
    picked_row_ = -1;
    open_stage();
    emit(Rows | Bar);
}

StageOrder SkillTool::bar_order(Who w) {
    StageOrder o;
    o.book = book_;
    o.foe = foe_;
    o.critical = critical_;
    const BarPlay& p = bar_play_;
    const bool five = skill_ == kFiveShow;
    const fx::BarForm* form = bar_form();
    if (skill_ == kStandShow) {
        o.stands = true;
        o.own.emplace_back().id = kStandShow;
    }
    o.skills = o.stands ? std::vector<uint32_t>{kStandShow} : five ? p.skills : whole_chain_ ? book_->chain_of(skill_) : std::vector<uint32_t>{skill_};
    o.cut_waits = five;
    const auto piece = [&](bool off) -> std::optional<ch::ManifestPiece> {
        const uint8_t type = off ? p.off : p.main;
        if (!skill_weapon(type)) return std::nullopt;
        const uint32_t skin = p.skins[off ? 1 : 0];
        if (skin == kOwnSkin)
            if (auto mine = own_weapon(w.caster.manifest, off, type)) return mine;
        if (skin != kOwnSkin && skin != kPlainSkin && host_.weapon_of_skin)
            if (auto made = host_.weapon_of_skin(skin)) return made;
        return host_.weapon(type);
    };
    o.main = piece(false);
    o.off = piece(true);
    const SkillWeapon* main = skill_weapon(p.main);
    o.main_left = bow(p.main);
    o.stance = main ? main->stance : o.off ? 'w' : 'u';
    // A weapon skill has the effects of the weapon it belongs to.
    const auto skin_at = [&](int place) -> uint32_t {
        const bool off = place >= 3 && place < kBarPicks && !fx::two_handed(p.main);
        const auto& of = off ? o.off : o.main ? o.main : o.off;
        return of ? of->skin_id : 0;
    };
    o.skin = skin_at(p.place);
    if (five)
        for (const int i : five_) o.skins.push_back(skin_at(i));
    o.caster = std::move(w.caster);
    if (!form) return o;
    o.worn = form->looks;
    if (form->creature) {   // another body, with what that holds
        const fx::CreatureMind* mind = minds_ ? minds_->find(form->creature) : nullptr;
        const float own = mind && mind->size > 0 ? mind->size : 1.f;
        o.caster = host_.creature(form->creature).caster;
        o.caster.size = form->size <= 0 ? own : form->times_own ? form->size * own : form->size;
    } else if (form->takes_hands()) {
        hold_form(o, *form);
    }
    return o;
}

// ------------------------------------------------------ what can be chosen --

std::vector<BuildTool::SpecLine> SkillTool::bar_lines() const {
    chat::BuildLink b;
    b.profession = bar_setup_.profession;
    b.specs = bar_setup_.lines;
    return builds_ ? BuildTool::spec_lines(*builds_, b) : std::vector<BuildTool::SpecLine>(3);
}

std::string SkillTool::bar_traits() const {
    std::string out;
    for (const BuildTool::SpecLine& line : bar_lines())
        if (!line.name.empty()) out += (out.empty() ? "" : ", ") + line.name;
    return out.empty() ? "None" : out;
}

std::vector<BarRow> SkillTool::bar_line_choices(size_t line) const {
    std::vector<BarRow> out;
    if (!builds_ || line >= bar_setup_.lines.size()) return out;
    chat::BuildLink b;
    b.profession = bar_setup_.profession;
    b.specs = bar_setup_.lines;
    const uint8_t now = b.specs[line].id;
    if (now) out.push_back({0, "Nothing", "Empties the line", 0, 0, false});
    for (const uint8_t id : build::specs_for(builds_->book, b, line)) {
        const build::Named& n = build::Names::of(builds_->names.specs, id);
        const auto there = std::ranges::find(b.specs, id, &chat::BuildLink::Spec::id);
        std::string about = builds_->book.spec(id)->elite ? "Elite" : "";
        if (there != b.specs.end() && id != now) about = "In line " + std::to_string(there - b.specs.begin() + 1);
        out.push_back({id, n.name.empty() ? "Specialization " + std::to_string(id) : n.name, std::move(about), kFilePicture, n.icon, id == now});
    }
    return out;
}

void SkillTool::choose_line(size_t line, uint8_t spec) {
    if (!builds_ || line >= bar_setup_.lines.size()) return;
    chat::BuildLink b;
    b.profession = bar_setup_.profession;
    b.specs = bar_setup_.lines;
    b = build::with_spec(builds_->book, b, line, spec);
    fx::BarSetup s = bar_setup_;
    s.lines = b.specs;
    // The third line is the elite one's: the box above says the same.
    const build::Spec* third = builds_->book.spec(s.lines[2].id);
    const uint8_t elite = third && third->elite ? third->id : uint8_t(0);
    if (elite != s.spec) s.spec = elite, s.form = 0;
    set_bar_setup(std::move(s));
}

void SkillTool::click_bar_trait(size_t line, size_t at) {
    chat::BuildLink b;
    b.specs = bar_setup_.lines;
    fx::BarSetup s = bar_setup_;
    s.lines = build::with_trait(b, line, at / 3, at % 3).specs;
    set_bar_setup(std::move(s));
}

std::vector<BarRow> SkillTool::bar_choices(int place) const {
    std::vector<BarRow> out;
    if (!bars_ || !bar_begun_) return out;
    for (const BarPickRow& r : bar_pick_rows(*bars_, bar_setup_, place, [&](uint32_t id) { return host_.name(kSkillType, id); }))
        out.push_back({r.bar, r.name, r.race ? "A skill of a people" : "", kSkillType, r.skill, r.now});
    return out;
}

void SkillTool::choose_bar(int place, uint32_t bar) {
    if (place < kBarPicks || place >= kBarKeys) return;
    fx::BarSetup s = bar_setup_;
    const auto at = static_cast<size_t>(place - kBarPicks);
    // One that is in another place already changes places, as in the game.
    for (size_t i = 0; i < s.picks.size(); ++i)
        if (i != at && s.picks[i] == bar) s.picks[i] = s.picks[at];
    s.picks[at] = bar;
    set_bar_setup(std::move(s));
}

uint32_t SkillTool::bar_skin(bool off) const {
    const auto it = bar_skins_.find((off ? bar_setup_.off : bar_setup_.main) | (off ? 256 : 0));
    return it == bar_skins_.end() ? kOwnSkin : it->second;
}

std::vector<BarRow> SkillTool::bar_skins(bool off) const {
    std::vector<BarRow> out;
    const uint8_t type = off ? bar_setup_.off : bar_setup_.main;
    if (!book_ || !skill_weapon(type) || !host_.map_ready()) return out;
    const uint32_t now = bar_skin(off);
    const auto at = static_cast<size_t>(who_);
    const auto mine = at < people_.size() ? own_weapon(people_[at].caster.manifest, off, type) : std::nullopt;
    const auto name = [&](uint32_t skin) { return host_.name(kSkinType, skin); };
    if (mine) out.push_back({kOwnSkin, mine->skin_name.empty() ? name(mine->skin_id) : mine->skin_name, "What the character has", kSkinType, mine->skin_id, now == kOwnSkin});
    out.push_back({kPlainSkin, "A plain one", "", 0, 0, now == kPlainSkin || (!mine && now == kOwnSkin)});
    const size_t first = out.size();
    if (host_.weapon_skins)
        for (const uint32_t skin : host_.weapon_skins(type)) {
            const bool own = book_->skin(skin) != nullptr;
            std::string n = name(skin);
            if (n.empty() && !own) continue;
            if (n.empty()) n = "Skin " + std::to_string(skin);
            out.push_back({skin, std::move(n), own ? "Has effects of its own" : "", kSkinType, skin, now == skin});
        }
    std::stable_sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(), [](const BarRow& a, const BarRow& b) {
        return a.about.empty() != b.about.empty() ? b.about.empty() : lower_text(a.name) < lower_text(b.name);
    });
    return out;
}

std::string SkillTool::bar_skin_name(bool off) const {
    const uint32_t now = bar_skin(off);
    const int type = off ? bar_setup_.off : bar_setup_.main;
    uint32_t skin = now;
    if (now == kOwnSkin) {
        const auto at = static_cast<size_t>(who_);
        const auto mine = at < people_.size() && host_.map_ready() ? own_weapon(people_[at].caster.manifest, off, type) : std::nullopt;
        if (mine && !mine->skin_name.empty()) return mine->skin_name;
        skin = mine ? mine->skin_id : kPlainSkin;
    }
    if (skin == kPlainSkin) return "A plain one";
    const std::string n = host_.name(kSkinType, skin);
    return n.empty() ? "Skin " + std::to_string(skin) : n;
}

void SkillTool::choose_skin(bool off, uint32_t skin) {
    if (skin == bar_skin(off)) return;
    bar_skins_[(off ? bar_setup_.off : bar_setup_.main) | (off ? 256 : 0)] = skin;
    emit(Bar);
    keep_bar();
    // The skill on show is done again with it.
    if (from_bar_ && skill_ && (skill_ == kFiveShow || bar_place() >= 0)) play_from_bar(skill_, bar_place_);
}

uint32_t SkillTool::picture_key(uint32_t type, uint32_t id) {
    return type == kSkinType ? id | kSkinIcon : type == kFilePicture ? id | kFileIcon : type == kBackPicture ? id | kBackIcon : id;
}

const SkillTool::Icon* SkillTool::picture_of(uint32_t type, uint32_t id, int side) {
    if (!id || (type != kSkillType && type != kSkinType && type != kFilePicture && type != kBackPicture)) return nullptr;
    return want_icon(picture_key(type, id), type == kBackPicture ? BuildTool::kBackground : side);
}

} // namespace castlemist::ui::shell
