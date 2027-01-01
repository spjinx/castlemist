/// @file
/// @brief The page of one thing, put together from what is read so far (castlemist/ui/one_page.h).

#include "castlemist/ui/one_page.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_type_names.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/shell_tooltip.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <tuple>

namespace castlemist::ui::shell {
namespace {

using Kind = OneSection::Kind;
using P = OnePart;

constexpr uint32_t kAchievementType = 0, kColour = 9, kRecipeType = 12, kCurrencyType = 14, kGliderSkin = 23, kUpgradeType = 27, kDecorationType = 30, kItemType = 35,
                   kMapType = 45, kMiniType = 48, kOutfitType = 51, kPointType = 52, kQuestType = 57, kSkillType = 64, kSkinType = 66, kCreatureType = 67, kStoryType = 68,
                   kTitleType = 73, kMasteryType = 75, kMasteryPointType = 76, kTraitType = 77, kBoxType = 240, kMountSkinType = 302, kNoveltyType = 410;
constexpr size_t kMostOfOne = 100;   // rows of one label

std::string number_text(double v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.2f", v);
    std::string out = s;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out;
}
std::string many(uint64_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }
void add_words(std::string& to, const std::string& more, const char* between = ", ") {
    if (!more.empty()) to += (to.empty() ? "" : between) + more;
}
std::string first_line(const std::string& s) { return s.substr(0, s.find('\n')); }
// A stored text as a name: without the holes at its ends that the game fills in, and nothing for "((554036))".
std::string name_line(const std::string& stored) {
    static constexpr std::string_view kHole = "\xE2\x80\xA6";
    std::string s = first_line(stored);
    if (gems::is_placeholder(s) || (s.starts_with("((") && s.ends_with("))"))) return {};
    if (!s.starts_with(kHole)) return s;   // one at the end alone belongs to the name
    while (s.starts_with(' ') || s.starts_with(kHole)) s.erase(0, s[0] == ' ' ? 1 : kHole.size());
    while (s.ends_with(' ') || s.ends_with(kHole)) s.erase(s.size() - (s.back() == ' ' ? 1 : kHole.size()));
    return s;
}

class Maker {
public:
    Maker(const PageThing& t, const OneFacts& f, const OneAsk& ask) : t_(t), o_(object_of(t)), f_(f), ask_(ask) {
        for (size_t i = 0; i < kSections; ++i) s_[i].kind = static_cast<Kind>(i), s_[i].title = section_title(static_cast<Kind>(i));
        p_.thing = t;
        if (o_.is) shown_.insert(key(o_.type, o_.id));
    }

    OnePage make() {
        if (o_.is) object();
        else file(static_cast<uint32_t>(t_.id));
        finish();
        return std::move(p_);
    }

private:
    static uint64_t key(uint32_t type, uint32_t id) { return uint64_t{type} << 32 | id; }
    OneSection& at(Kind k) { return s_[static_cast<size_t>(k)]; }
    void wait(Kind k, P part) { at(k).waits |= !f_.has(part); }
    void there() { p_.there = true; }

    // -------------------------------------------------------- names --

    std::string text(uint32_t number) const { return number && ask_.text ? ask_.text(number).text : std::string(); }
    bool locked(uint32_t number) const { return number && ask_.text && ask_.text(number).locked; }
    std::string name(uint32_t type, uint32_t id) const {
        if (type == kMapType) {
            const format::MapName* m = ask_.maps ? ask_.maps->by_id(id) : nullptr;
            return m ? m->name : std::string();
        }
        return ask_.name ? ask_.name(type, id) : std::string();
    }
    // The name to show, and "Item 12" for a thing without one.
    std::string shown(uint32_t type, uint32_t id, uint32_t number = 0) const {
        if (std::string s = name(type, id); !s.empty()) return s;
        if (std::string s = name_line(text(number)); !s.empty()) return s;
        return page_word(page_of_content(type, id)) + " " + std::to_string(id) + (locked(number) ? " (name locked)" : "");
    }
    FileWord word(uint32_t file) const { return ask_.file ? ask_.file(file) : FileWord{}; }
    uint32_t icon_of(uint32_t type, uint32_t id) const {
        if (!ask_.content_map) return 0;
        for (const uint32_t file : cmap::resolve_all(type, id))
            if (word(file).sort == FileSort::Picture) return file;
        if (type == kItemType)
            for (const cmap::ContentLink& l : cmap::item_links(id))
                if (!l.via_item)
                    for (const uint32_t file : cmap::resolve_all(l.type, l.id))
                        if (word(file).sort == FileSort::Picture) return file;
        return 0;
    }

    // --------------------------------------------------------- rows --

    size_t of_label(Kind k, const std::string& label) const { return static_cast<size_t>(std::ranges::count(s_[static_cast<size_t>(k)].rows, label, &OneRow::label)); }
    OneRow* add(Kind k, OneRow row) {
        if (of_label(k, row.label) >= kMostOfOne) {
            ++at(k).more;
            return nullptr;
        }
        at(k).rows.push_back(std::move(row));
        return &at(k).rows.back();
    }
    void say(Kind k, const char* label, std::string words, bool guess = false) {
        if (words.empty()) return;
        OneRow r;
        r.label = label, r.text = std::move(words), r.guess = guess;
        add(k, std::move(r));
    }
    void about(const char* label, std::string words, bool guess = false) { say(Kind::About, label, std::move(words), guess); }

    // A thing: a click goes to its page. Each stands once under one label.
    OneRow* thing(Kind k, const char* label, uint32_t type, uint32_t id, std::string note = {}, uint32_t text_number = 0, uint32_t icon = 0, bool guess = false) {
        const PageThing to = page_of_content(type, id);
        if (to == t_) return nullptr;
        for (OneRow& r : at(k).rows)
            if (r.page == to && r.label == label) {
                if (!note.empty() && r.note.find(note) == std::string::npos) add_words(r.note, note, "; ");
                return &r;
            }
        shown_.insert(key(type, id));
        OneRow r;
        r.label = label, r.note = std::move(note), r.guess = guess, r.page = to;
        if (of_label(k, r.label) < kMostOfOne) r.text = shown(type, id, text_number), r.icon = icon ? icon : icon_of(type, id);
        if (type == kMapType) {
            const format::MapName* m = ask_.maps ? ask_.maps->by_id(id) : nullptr;
            if (m && m->file_id) r.opens = OneRow::Opens::Map, r.file = m->file_id;
        } else if (favorite_home(to.kind) != FavoriteHome::Nowhere) {
            r.opens = OneRow::Opens::Window, r.window = to;
        }
        return add(k, std::move(r));
    }

    void file_row(Kind k, const char* label, uint32_t file, std::string note = {}, bool guess = false) {
        if (!file) return;
        for (const OneRow& r : at(k).rows)
            if (r.file == file && r.opens == OneRow::Opens::File) return;
        const std::string number = "File " + std::to_string(file);
        OneRow r;
        r.label = label, r.file = file, r.guess = guess, r.opens = OneRow::Opens::File, r.page = {character::kFileKind, file};
        std::string called = ask_.file_name ? ask_.file_name(file) : std::string();
        if (called.starts_with("~")) called.erase(0, called.find_first_not_of("~ ")), called = "~ " + called;
        r.text = called.empty() ? number : called;
        r.note = called.empty() ? std::move(note) : number + (note.empty() ? "" : ", " + note);
        if (word(file).sort == FileSort::Picture) r.icon = file;
        if (r.page == t_) r.page = {};
        add(k, std::move(r));
    }
    // A file of the thing: under its looks or its sounds, and in the list of all files.
    void own_file(uint32_t file, const char* model_word = "Model") {
        if (!file || !own_.insert(file).second) return;
        const FileWord w = word(file);
        switch (w.sort) {
        case FileSort::Picture:
            file_row(Kind::Looks, "Picture", file);
            if (!p_.picture) p_.picture = file;
            break;
        case FileSort::Model:
            file_row(Kind::Looks, model_word, file);
            if (!p_.model) p_.model = file;
            break;
        case FileSort::Sound: file_row(Kind::Sounds, "Sound", file); break;
        default: break;
        }
        file_row(Kind::Files, w.word.empty() ? "File" : w.word.c_str(), file, w.sort == FileSort::Gone ? "not in this archive" : "");
    }
    void dye(uint32_t slot, uint32_t color, const char* material = "") {
        if (!color) return;
        OneRow r;
        r.label = "Dye slot " + std::to_string(slot + 1);
        r.text = shown(kColour, color);
        r.note = material;
        if (ask_.dye) r.color = ask_.dye(color);
        add(Kind::Looks, std::move(r));
    }

    // ------------------------------------------------- every object --

    const chat::LinkRow* link_row(uint32_t type, uint32_t id) const {
        if (!f_.links) return nullptr;
        for (size_t k = 0; k < chat::kLinkKinds; ++k)
            if (chat::link_kinds()[k].type == type)
                if (const int at = f_.links->find(k, id); at >= 0) return &f_.links->rows()[static_cast<size_t>(at)];
        return nullptr;
    }

    void object() {
        const uint32_t type = o_.type, id = o_.id;
        p_.number = page_word(t_) + " " + std::to_string(id);
        p_.home = favorite_home_name(favorite_home(t_.kind));
        p_.name = name(type, id);
        p_.wiki.kind = type == kMapType ? WikiKind::Map : wiki_kind_of(type), p_.wiki.number = id;
        for (const chat::LinkKind& k : chat::link_kinds())
            if (k.type == type) p_.link = chat::encode_id(k.header, id);

        if (const chat::LinkRow* r = link_row(type, id)) {
            there();
            called(r->text);
            if (type == kItemType) p_.line = item_facts(*r), about("Text", text(r->about));
        }
        if (type == kSkinType) skin(id);
        else if (type == kItemType) item(id);
        else if (type == kCreatureType) creature(id);
        else if (type == kAchievementType) achievement(id);
        else if (type == kRecipeType) recipe(id);
        else if (type == kQuestType) quest(id);
        else if (type == kStoryType) the_story(id);
        else if (type == kMapType) map(id);
        else if (type == kPointType) point(id);
        else if (type == kTitleType || type == kMasteryType || type == kMasteryPointType) of_achievements(type, id);
        else if (type == transform::kType) form(id);
        collectible(type, id);
        more_skin(type, id);
        craft(type, id);
        if (tooltip::Tooltips::has_tooltip(type)) tip(type, id);
        if (type == kSkillType) skill(id);
        if (ask_.content_map) {
            for (const uint32_t file : cmap::resolve_all(type, id)) there(), own_file(file);
            if (const uint32_t script = cmap::own_sound(type, id)) there(), file_row(Kind::Sounds, "Own sounds", script), own_file(script);
            for (const cmap::ContentRef& r : cmap::granted_by(type, id)) thing(Kind::From, "Comes with", r.type, r.id);
            if (const uint16_t who = cmap::professions()->of(type, id)) {
                std::string s;
                for (size_t i = 0; i < cmap::kProfessions.size(); ++i)
                    if (who >> i & 1) add_words(s, std::string(cmap::kProfessions[i]));
                about("Profession", s);
            }
        }
        rewards(type, id);
        shop(type, id);
        forms_of(type, id);
        web(type, id);
        places();
    }

    // The name out of a text number, when the program knows no better one.
    void called(uint32_t number) {
        if (!number || !p_.name.empty()) return;
        std::string s = name_line(text(number));
        if (!s.empty()) p_.name = std::move(s), p_.locked = false;
        else if (locked(number)) p_.locked = true;
    }

    // -------------------------------------------------------- kinds --

    // An armor piece has no model of its own: a character wears it.
    void worn(uint32_t skin) {
        if (p_.made) return;
        p_.made.emplace();
        p_.made->kind = collect::Kind::Outfit, p_.made->id = skin, p_.made->skins = {skin}, p_.made->no_model = collect::NoModel::Worn;
    }
    void skin(uint32_t id) {
        if (!ask_.content_map) return;
        const auto facts = cmap::skin_facts().find(id);
        if (facts == cmap::skin_facts().end()) return;
        there();
        p_.line = skin_facts_text(facts->second);
        if (const cmap::ArmorSkinFacts* a = cmap::armor_skin(id)) {
            for (uint32_t i = 0; i < 4; ++i) dye(i, a->default_dyes[i]);
            if (a->races) {
                std::string who;
                constexpr std::pair<uint8_t, const char*> kRaces[] = {
                    {cmap::kRaceAsura, "Asura"}, {cmap::kRaceCharr, "Charr"}, {cmap::kRaceHuman, "Human"}, {cmap::kRaceNorn, "Norn"}, {cmap::kRaceSylvari, "Sylvari"}};
                for (const auto& [bit, race] : kRaces)
                    if (a->races & bit) add_words(who, race);
                about("Only for", who);
            }
            if (a->token) worn(id);
            for (const cmap::ArmorEffect& e : cmap::armor_effects(id)) {
                if (!e.file) continue;
                const char* when = e.when & cmap::ArmorEffect::kInCombat ? "in a fight" : e.when & cmap::ArmorEffect::kOutOfCombat ? "out of a fight" : "";
                file_row(Kind::Looks, "Effect", e.file, when);
                file_row(Kind::Files, "Effect", e.file);
                own_.insert(e.file);
            }
        }
        static constexpr const char* kMaterials[] = {"", "cloth", "leather", "metal", "fur"};
        for (const cmap::BackDye& d : cmap::back_dyes(id)) dye(d.slot, d.color_id, d.material < 5 ? kMaterials[d.material] : "");
        if (!cmap::armor_skin(id))
            for (const cmap::SkinDye& d : cmap::outfit_dyes(id)) dye(d.slot, d.color_id);
        for (const auto& [outfit, skins] : cmap::outfits())
            if (std::ranges::find(skins, id) != skins.end()) thing(Kind::From, "Part of the outfit", kOutfitType, outfit);
        wait(Kind::Looks, P::Packs);
        if (f_.skills)
            if (const skillfx::BookSkin* s = f_.skills->skin(id)) effects(s->parts, "Effect of its own");
    }

    void item(uint32_t id) {
        if (ask_.content_map)
            for (const cmap::ContentLink& l : cmap::item_links(id)) {
                if (l.via_item) {
                    thing(Kind::Looks, "Look inside", l.type, l.id, "from " + shown(kItemType, l.via_item));
                    continue;
                }
                thing(Kind::Looks, "Look", l.type, l.id);
                for (const uint32_t file : cmap::resolve_all(l.type, l.id)) looks_.push_back(file);
                if (l.type == kSkinType)
                    if (const cmap::ArmorSkinFacts* a = cmap::armor_skin(l.id); a && a->token) worn(l.id);
            }
        wait(Kind::Looks, P::Collectibles);
        if (f_.collectibles)
            for (const collect::Collectible& c : f_.collectibles->list)
                if (c.item == id) {
                    thing(Kind::Looks, "Unlocks", collect::content_type(c.kind), c.id, collect::kind_word(c.kind), c.name_text, c.icon);
                    if (c.model()) looks_.push_back(c.model());
                    else if (c.has_model() && !p_.made) p_.made = c;
                }
        wait(Kind::Looks, P::MoreSkins);
        if (f_.more)
            for (const collect::MoreSkin& m : f_.more->list)
                if (m.item == id) {
                    thing(Kind::Looks, "Unlocks", collect::content_type(m.kind), m.id, "", m.name_text, m.icon);
                    looks_.insert(looks_.end(), m.models.begin(), m.models.end());
                }
        wait(Kind::For, P::Recipes);
        if (!f_.recipes) return;
        for (const recipes::Recipe& r : f_.recipes->list())
            if (std::ranges::find(r.sheets, id) != r.sheets.end()) recipe_row(Kind::For, "Teaches", r);
        if (const recipes::Thing* x = f_.recipes->thing({recipes::Kind::Item, id})) there(), called(x->text), own_file(x->icon);
    }

    void effects(const std::vector<skillfx::SkillPart>& all, const char* label) {
        const uint32_t model = p_.model, picture = p_.picture;   // the page shows no lone effect at its top
        for (const skillfx::SkillPart& s : all) {
            const char* note = s.moment & skillfx::moment::kByServer ? "the game's server starts it" : "";
            if (s.model) file_row(Kind::Looks, label, s.model, note), own_file(s.model, label);
            if (s.picture) file_row(Kind::Looks, "On the ground", s.picture, note), own_file(s.picture);
            if (s.sound) file_row(Kind::Sounds, "Sound", s.sound, note), own_file(s.sound);
        }
        p_.model = model, p_.picture = picture;
    }

    void skill(uint32_t id) {
        for (const Kind k : {Kind::Looks, Kind::Sounds, Kind::Skills, Kind::For}) wait(k, P::Packs);
        if (!f_.skills) return;
        if (const skillfx::BookSkill* b = f_.skills->find(id)) {
            there();
            effects(b->parts, "Effect");
            if (b->buff) about("Kind", "An effect on a character, not something one does");
        }
        const std::vector<uint32_t> chain = f_.skills->chain_of(id);
        if (chain.size() > 1)
            for (size_t i = 0; i < chain.size(); ++i) thing(Kind::Skills, "Chain", kSkillType, chain[i], "hit " + std::to_string(i + 1) + " of " + std::to_string(chain.size()));
        for (const skillfx::BookSlot* s : f_.skills->slots_of(id)) {
            static constexpr const char* kElements[] = {"", "Fire", "Water", "Air", "Earth"};
            static constexpr const char* kWho[] = {"", "Guardian", "Warrior", "Engineer", "Ranger", "Thief", "Elementalist", "Mesmer", "Necromancer", "Revenant"};
            std::string words;
            if (s->profession > 0 && s->profession < 10) words = kWho[s->profession];
            cmap::SkinFacts weapon;
            weapon.type = cmap::SkinFacts::kWeapon, weapon.part = s->weapon;
            add_words(words, skin_facts_text(weapon));
            if (s->element > 0 && s->element < 5) add_words(words, kElements[s->element]);
            about("On the skill bar", words + ", key " + std::to_string(s->slot));
        }
        if (!f_.creatures) return;
        for (const npc::Creature& c : f_.creatures->creatures)
            for (const npc::CreatureSkill& k : f_.creatures->skills_of(c))
                if (k.skill == id) {
                    thing(Kind::For, k.from == npc::SkillFrom::Buff ? "Always on" : "Done by", kCreatureType, c.id, c.rank == npc::Rank::Normal ? "" : npc::rank_name(c.rank));
                    break;
                }
    }

    void tip(uint32_t type, uint32_t id) {
        wait(Kind::About, P::Packs);
        if (!f_.tips) return;
        const tooltip::Tooltip t = f_.tips->make(type, id);
        if (!t.found) return;
        there();
        if (p_.name.empty()) p_.name = name_line(t.name), p_.locked = t.name_locked;
        if (std::string line = tooltip_about(t); p_.line.empty() || (type == kItemType && !line.empty())) p_.line = std::move(line);   // rarity and sort
        if (of_label(Kind::About, "Text") == 0) about("Text", t.text.empty() && t.text_locked ? "The game keeps this text locked." : t.text);
        for (const TooltipRow& r : tooltip_corner(t)) about("Cost", r.text + (r.pve.empty() ? "" : " (" + r.pve + ")"));
        std::string head;   // "Superior Sigil of Strength:" goes with the line under it
        for (const TooltipRow& r : tooltip_rows(t)) {
            if (r.title) head = r.text + (r.text.ends_with(':') ? "" : ":");
            if (r.title || r.text.empty()) continue;
            OneRow row;
            row.label = "Fact", row.text = head.empty() ? r.text : head + " " + r.text, row.note = r.note, row.icon = r.icon;
            head.clear();
            add_words(row.note, r.pve);
            add(Kind::About, std::move(row));
        }
        about("Note", t.mode_note);
        for (const std::string& s : t.needs) about("Needs", s);
        for (const std::string& s : t.notes) about("Note", s);
        for (const tooltip::Line& l : t.lines)
            if (l.link_id) thing(Kind::Skills, "Works with", l.link_type, l.link_id);
        for (const tooltip::Line& l : t.lines)
            if (l.trait) thing(Kind::Skills, "Changed by", kTraitType, l.trait);
    }

    void creature(uint32_t id) {
        for (const Kind k : {Kind::About, Kind::Skills, Kind::World}) wait(k, P::Packs);
        if (const npc::Creature* c = f_.creatures ? f_.creatures->find(id) : nullptr) {
            there();
            const npc::CreatureBook& book = *f_.creatures;
            p_.line = npc::rank_name(c->rank);
            about("Rank", p_.line);
            if (c->family >= 0) {
                const npc::CreatureFamily& family = book.families[static_cast<size_t>(c->family)];
                const std::string own = text(family.name_text);
                about("Family", own.empty() ? family.code_name : own);
            }
            if (c->size > 0 && c->size != 1) about("Size", number_text(c->size) + " times its model");
            if (c->break_bar) about("Break bar", "Yes");
            if (c->walk > 0) about("Walks", number_text(c->walk) + " units a second");
            if (c->run > 0) about("Runs", number_text(c->run) + " units a second", true);
            std::string uses;
            for (const auto& [bit, use] : {std::pair(npc::kUsedAsMini, "a minipet"), std::pair(npc::kUsedAsPet, "a ranger pet"), std::pair(npc::kUsedAsMount, "a mount"),
                                           std::pair(npc::kUsedAsSummon, "a summoned creature"), std::pair(npc::kUsedAsForm, "a form a player turns into")})
                if (c->uses & bit) add_words(uses, use);
            say(Kind::For, "Also used as", uses);
            for (const npc::CreatureSkill& k : book.skills_of(*c)) {
                const npc::SkillFacts* facts = book.skill(k.skill);
                std::string note;
                if (facts && facts->recharge) add_words(note, "again after " + number_text(facts->recharge / 1000.0) + " s");
                if (facts && facts->range > 0) add_words(note, "range " + number_text(facts->range));
                const char* label = k.from == npc::SkillFrom::Buff ? "Always on it" : k.from == npc::SkillFrom::Weapon ? "With its weapon" : k.from == npc::SkillFrom::Own ? "When it dies" : "Skill";
                thing(Kind::Skills, label, kSkillType, k.skill, note, facts ? facts->name_text : 0, 0, k.from == npc::SkillFrom::Own);
            }
            if (c->folder >= 0) say(Kind::World, "Kept under", npc::folder_words(book.folders[static_cast<size_t>(c->folder)]), true);
        }
        p_.notes.emplace_back("Its level, the places it stands at and what it drops are not in the game files. The game's server decides them.");
        wait(Kind::For, P::Collectibles);
        if (f_.collectibles)
            for (const collect::Collectible& m : f_.collectibles->list)
                if (m.creature == id) {
                    thing(Kind::For, "As a mini", collect::content_type(m.kind), m.id, "", m.name_text ? m.name_text : m.item_text, m.icon);
                    if (!m.model() && !p_.made) p_.made = m;
                }
        wait(Kind::World, P::Stories);
        if (!f_.stories) return;
        for (const story::Map& m : f_.stories->maps)
            for (const uint32_t s : m.scenes)
                if (const auto& cast = f_.stories->scenes[s].cast; std::ranges::find(cast, id, &story::Person::creature) != cast.end()) {
                    thing(Kind::World, "Talks in", kMapType, m.id, "", m.name_text, m.picture);
                    break;
                }
    }

    // ------------------------------------------------- achievements --

    void achievement_row(Kind k, const char* label, uint32_t at_place, std::string note = {}) {
        const achieve::Achievement& a = f_.achievements->list[at_place];
        thing(k, label, kAchievementType, a.id, std::move(note), a.name_text, f_.achievements->icon_of(a));
    }
    void gift(const char* label, const achieve::Gift& g, const std::string& note = {}) {
        if (!g) return;
        const achieve::Thing& x = f_.achievements->things[g.thing];
        std::string n = g.count > 1 ? std::to_string(g.count) + " of them" : std::string();
        add_words(n, note);
        thing(Kind::For, label, achieve::content_type(x.kind), x.id, n, x.name_text, x.icon);
    }

    void achievement(uint32_t id) {
        for (const Kind k : {Kind::About, Kind::Looks, Kind::From, Kind::For}) wait(k, P::Achievements);
        const uint32_t place = f_.achievements ? f_.achievements->find(id) : achieve::kNone;
        if (place == achieve::kNone) return;
        there();
        const achieve::Achievements& all = *f_.achievements;
        const achieve::Achievement& a = all.list[place];
        called(a.name_text);
        const uint32_t goal = a.goal();
        about("Text", text(a.about_text));
        about("What to do", achieve::fill_goal(text(a.task_text), goal, false));
        about("Counts", achieve::fill_goal(text(a.count_text), goal, true));
        about("Until then", text(a.locked_text));
        if (a.points()) p_.line = many(a.points(), "point", "points");
        if (a.daily()) add_words(p_.line, "daily");
        if (a.weekly()) add_words(p_.line, "weekly");
        for (const achieve::Tier& tier : a.tiers) {
            if (a.tiers.size() > 1) about("Tier", std::to_string(tier.count) + " for " + many(tier.points, "point", "points"));
            gift("Gives", tier.gift, "at " + std::to_string(tier.count));
        }
        if (a.repeats) about("Again", a.point_cap ? "It can be done again, for up to " + many(a.point_cap, "point", "points") : "It can be done again");
        for (const uint32_t c : a.categories) about("Category", text(all.categories[c].name_text));
        own_file(all.icon_of(a));
        gift("Gives", a.gift), gift("Gives", a.daily_extra, "daily bonus");
        if (a.coins) say(Kind::For, "Gives", std::to_string(a.coins / 10000) + " gold " + std::to_string(a.coins / 100 % 100) + " silver " + std::to_string(a.coins % 100) + " copper");
        if (a.title != achieve::kNone) thing(Kind::For, "Title", kTitleType, all.titles[a.title].id, "", all.titles[a.title].name_text);
        if (a.point != achieve::kNone) thing(Kind::For, "Mastery point", kMasteryPointType, all.points[a.point].id);
        if (a.before != achieve::kNone) achievement_row(Kind::From, "First do", a.before);
        for (uint32_t i = 0; i < all.list.size(); ++i)
            if (all.list[i].before == place) achievement_row(Kind::For, "Needed by", i);
        for (const achieve::Step& s : a.steps) {
            const std::string words = text(s.text);
            if (s.things.empty()) about("Step", words);
            for (const uint32_t x : s.things) {
                const achieve::Thing& what = all.things[x];
                if (what.kind == achieve::Thing::Kind::Area) say(Kind::World, "Area", shown(achieve::content_type(what.kind), what.id, what.name_text));
                else thing(Kind::From, "Step", achieve::content_type(what.kind), what.id, words, what.name_text, what.icon);
            }
        }
    }

    // Titles, masteries and mastery points.
    void of_achievements(uint32_t type, uint32_t id) {
        for (const Kind k : {Kind::About, Kind::From}) wait(k, P::Achievements);
        if (!f_.achievements) return;
        const achieve::Achievements& all = *f_.achievements;
        if (type == kTitleType) {
            for (const achieve::Title& x : all.titles) {
                if (x.id != id) continue;
                there(), called(x.name_text);
                p_.line = "Title";
                for (const uint32_t g : x.givers) achievement_row(Kind::From, "Achievement", g);
                if (!x.givers.empty()) p_.wiki.other = all.list[x.givers.front()].id;
            }
        } else if (type == kMasteryType) {
            for (const achieve::Mastery& m : all.masteries) {
                if (m.id != id) continue;
                there(), called(m.name_text), own_file(m.picture);
                if (m.region != achieve::kNone) p_.line = text(all.regions[m.region].name_text);
                about("Needs", text(m.need_text));
                size_t n = 0;
                for (const achieve::MasteryLevel& l : m.levels) {
                    OneRow r;
                    r.label = "Level " + std::to_string(++n), r.text = text(l.name_text), r.icon = l.icon;
                    r.note = many(l.points, "point", "points") + ", " + std::to_string(l.experience) + " experience";
                    add_words(r.note, text(l.about_text), ". ");
                    add(Kind::About, std::move(r));
                }
            }
        } else {
            for (const achieve::MasteryPoint& x : all.points) {
                if (x.id != id) continue;
                there();
                if (x.region != achieve::kNone) p_.line = text(all.regions[x.region].name_text), own_file(all.regions[x.region].icon);
                for (const uint32_t g : x.givers) achievement_row(Kind::From, "Achievement", g);
                if (x.on_map && x.map) spot("On the map", x.map, x.pos, text(x.area_text));
            }
        }
    }
    // A place in a map.
    void spot(const char* label, uint32_t map, const std::array<float, 3>& pos, std::string note) {
        if (OneRow* r = thing(Kind::World, label, kMapType, map, std::move(note)); r && r->opens == OneRow::Opens::Map) r->at = pos;
    }

    // Who gives it, who asks for it.
    void rewards(uint32_t type, uint32_t id) {
        if (type != kItemType && type != kSkinType && type != kMiniType) return;
        wait(Kind::From, P::Achievements), wait(Kind::For, P::Achievements);
        if (!f_.achievements) return;
        const achieve::Achievements& all = *f_.achievements;
        std::set<uint32_t> me;
        for (uint32_t i = 0; i < all.things.size(); ++i)
            if ((achieve::content_type(all.things[i].kind) == type && all.things[i].id == id) || (type == kItemType && all.things[i].item == id)) me.insert(i);
        if (me.empty()) return;
        there();
        for (uint32_t i = 0; i < all.list.size(); ++i) {
            const achieve::Achievement& a = all.list[i];
            bool gives = me.contains(a.gift.thing) || me.contains(a.daily_extra.thing);
            for (const achieve::Tier& t : a.tiers) gives |= me.contains(t.gift.thing);
            if (gives) achievement_row(Kind::From, "Achievement", i);
            bool asks = false;
            for (const achieve::Step& s : a.steps) asks |= std::ranges::any_of(s.things, [&](uint32_t x) { return me.contains(x); });
            if (asks) achievement_row(Kind::For, "Counts for", i);
        }
    }

    // ------------------------------------------------------ recipes --

    std::string recipe_thing(recipes::Key k) const {
        const recipes::Thing* x = f_.recipes->thing(k);
        return shown(recipes::content_type(k.kind), k.id, x ? x->text : 0);
    }
    void recipe_row(Kind k, const char* label, const recipes::Recipe& r, uint64_t count = 0) {
        std::string note = recipes::crafts_text(r);
        if (r.rating) add_words(note, "rating " + std::to_string(r.rating));
        if (count) note = std::to_string(count) + " of them; " + note;
        const recipes::Thing* made = f_.recipes->thing(r.makes.what);
        if (OneRow* row = thing(k, label, kRecipeType, r.id, note, r.text, made ? made->icon : 0)) row->text = recipe_thing(r.makes.what);
    }
    void recipe(uint32_t id) {
        for (const Kind k : {Kind::About, Kind::From, Kind::For}) wait(k, P::Recipes);
        const int at = f_.recipes ? f_.recipes->find(id) : -1;
        if (at < 0) return;
        there();
        const recipes::Recipe& r = f_.recipes->list()[static_cast<size_t>(at)];
        const auto row = [&](Kind k, const char* label, const recipes::Amount& a) {
            const recipes::Thing* x = f_.recipes->thing(a.what);
            thing(k, label, recipes::content_type(a.what.kind), a.what.id, std::to_string(a.count) + " of them", x ? x->text : 0, x ? x->icon : 0);
        };
        called(r.text);
        if (p_.name.empty()) p_.name = recipe_thing(r.makes.what);
        p_.link = r.link(), p_.wiki.other = r.item;
        p_.line = recipes::crafts_text(r) + (r.rating ? ", rating " + std::to_string(r.rating) : "");
        about("Crafts", recipes::crafts_text(r));
        if (r.rating) about("Rating", std::to_string(r.rating));
        about("Group", recipes::sort_name(r.sort));
        if (r.ms) about("Takes", r.ms == 1000 ? "1 second" : number_text(r.ms / 1000.0) + " seconds");
        about("Needs", recipes::needs_text(r));
        row(Kind::For, "Makes", r.makes);
        if (r.upgrade) thing(Kind::For, "Gives too", kUpgradeType, r.upgrade);
        for (const recipes::Amount& a : r.parts) row(Kind::From, "Made of", a);
        say(Kind::From, "How to learn it", recipes::learned_text(r, [&](recipes::Key k) { return recipe_thing(k); }));
        for (const uint32_t sheet : r.sheets) thing(Kind::From, "Learned from", kItemType, sheet);
        if (const recipes::Thing* x = f_.recipes->thing(r.makes.what)) own_file(x->icon);
    }
    void craft(uint32_t type, uint32_t id) {
        recipes::Key me{recipes::Kind::Item, id};
        if (type == kCurrencyType) me.kind = recipes::Kind::Currency;
        else if (type == kUpgradeType) me.kind = recipes::Kind::GuildUpgrade;
        else if (type == kDecorationType) me.kind = recipes::Kind::Decoration;
        else if (type != kItemType) return;
        wait(Kind::From, P::Recipes), wait(Kind::For, P::Recipes);
        if (!f_.recipes) return;
        const recipes::Thing* x = f_.recipes->thing(me);
        if (!x) return;
        there(), called(x->text);
        if (type != kItemType) about("Text", text(x->about)), own_file(x->icon);
        for (const uint32_t r : f_.recipes->making(me)) recipe_row(Kind::From, "Recipe", f_.recipes->list()[r]);
        for (const uint32_t r : f_.recipes->using_it(me)) {
            const recipes::Recipe& rec = f_.recipes->list()[r];
            uint64_t n = 0;
            for (const recipes::Amount& a : rec.parts)
                if (a.what == me) n += a.count;
            recipe_row(Kind::For, "Used in", rec, n);
        }
    }

    // ---------------------------------------------------- Gem Store --

    void shop(uint32_t type, uint32_t id) {
        bool sells = false;
        for (int k = 0; k <= static_cast<int>(gems::Thing::Kind::Doorway); ++k) sells |= gems::content_type(static_cast<gems::Thing::Kind>(k)) == type;
        if (!sells) return;
        wait(Kind::From, P::GemStore);
        if (!f_.gems) return;
        const gems::GemStore& all = *f_.gems;
        const auto is_me = [&](const gems::Thing& x) { return gems::content_type(x.kind) == type && x.id == id; };
        const auto row = [&](Kind k, const char* label, const gems::Thing& x, std::string note) { thing(k, label, gems::content_type(x.kind), x.id, std::move(note), x.name_text, x.icon); };
        for (const gems::Thing& x : all.things) {
            const char* some = x.some ? "only some of what is inside comes out" : "";
            if (is_me(x)) {
                there(), called(x.name_text);
                if (x.offer != gems::kNone) sold(all.offers[x.offer]);
                for (const gems::Section& s : x.inside)
                    for (const gems::Many& m : s.things) {
                        std::string note = m.count > 1 ? std::to_string(m.count) + " of them" : std::string();
                        add_words(note, some);
                        row(Kind::For, "Holds", all.things[m.at], note);
                    }
            }
            if (x.opens != gems::kNone && is_me(all.things[x.opens])) row(Kind::From, "Comes with", x, "");
            for (const gems::Section& s : x.inside)
                if (std::ranges::any_of(s.things, [&](const gems::Many& m) { return is_me(all.things[m.at]); })) row(Kind::From, "Comes out of", x, some);
        }
    }
    void sold(const gems::Offer& o) {
        OneRow r;
        r.label = "Gem Store", r.text = std::string("The shop can sell it, under ") + gems::group_name(o.group);
        r.guess = o.shops == gems::kOtherShop;
        r.note = r.guess ? "only the shop of the Chinese game" : "the game's server decides when, and for how much";
        if (o.id && o.kind == gems::Offer::Kind::Item) r.opens = OneRow::Opens::Window, r.window = {favorite::kGemItem, o.id};
        add(Kind::From, std::move(r));
        for (const uint32_t p : o.packages) {
            const std::string s = first_line(text(f_.gems->offers[p].name_text));
            say(Kind::From, "In the package", s.empty() || gems::is_placeholder(s) ? "One without a name" : s);
        }
    }

    // -------------------------------------------------- collectibles --

    void collectible(uint32_t type, uint32_t id) {
        bool mine = false;
        for (size_t k = 0; k < collect::kKinds; ++k) mine |= collect::content_type(static_cast<collect::Kind>(k)) == type;
        if (!mine) return;
        for (const Kind k : {Kind::About, Kind::Looks, Kind::From}) wait(k, P::Collectibles);
        if (!f_.collectibles) return;
        for (const collect::Collectible& c : f_.collectibles->list) {
            if (collect::content_type(c.kind) != type || c.id != id) continue;
            there();
            called(c.name_text), called(c.item_text), called(c.creature_text);
            p_.line = collect::kind_word(c.kind);
            if (c.kind == collect::Kind::Mount) p_.line += std::string(", ") + collect::mount_name(c.mount());
            if (c.kind == collect::Kind::Novelty) p_.line += std::string(", ") + collect::slot_name(c.slot());
            about("Text", text(c.about_text));
            p_.link = c.link(), p_.wiki.other = c.item;
            if (c.item) thing(Kind::From, "Comes with", kItemType, c.item, "", c.item_text);
            if (c.creature) thing(Kind::Looks, "Looks like", kCreatureType, c.creature, "", c.creature_text);
            for (const uint32_t file : c.models) own_file(file);
            own_file(c.icon);
            if (!c.model() && c.has_model()) p_.made = c;
            if (!c.has_model()) say(Kind::Looks, "Model", collect::no_model_text(c.no_model));
            for (uint32_t i = 0; i < c.dyes.size(); ++i) dye(i, c.dyes[i].color);
            for (const uint32_t s : c.skins) thing(Kind::Looks, "Piece", kSkinType, s);
        }
    }
    void more_skin(uint32_t type, uint32_t id) {
        bool mine = false;
        for (size_t k = 0; k < collect::kMoreKinds; ++k) mine |= collect::content_type(static_cast<collect::MoreKind>(k)) == type;
        if (!mine) return;
        wait(Kind::Looks, P::MoreSkins), wait(Kind::From, P::MoreSkins);
        if (!f_.more) return;
        for (const collect::MoreSkin& m : f_.more->list) {
            if (collect::content_type(m.kind) != type || m.id != id) continue;
            there(), called(m.name_text), called(m.item_text);
            if (m.kind == collect::MoreKind::Tool || m.kind == collect::MoreKind::FishingRod) p_.line = collect::tool_word(m.use);
            about("Text", text(m.about_text));
            p_.wiki.other = m.item;
            if (m.item) thing(Kind::From, "Comes with", kItemType, m.item, "", m.item_text);
            if (m.item && p_.link.empty()) p_.link = chat::encode_id(0x02, m.item);
            for (const uint32_t file : m.models) own_file(file);
            own_file(m.icon);
            for (uint32_t i = 0; i < m.dyes.size(); ++i) dye(i, m.dyes[i].color);
        }
    }

    // ------------------------------------------------------ stories --

    // Its own name, that of the story it is the only quest of, or, likely, its map's.
    std::string quest_name(uint32_t place, bool& guess) const {
        const story::Stories& all = *f_.stories;
        const story::Quest& q = all.quests[place];
        guess = false;
        if (std::string s = name(kQuestType, q.id); !s.empty()) return s;
        if (std::string s = name_line(text(q.name_text)); !s.empty()) return s;
        if (q.story != story::kNone && all.only_quest(all.stories[q.story]) == place)
            if (std::string s = story::quest_name_of_story(text(all.stories[q.story].name_text)); !s.empty()) return s;
        guess = true;
        for (const uint32_t m : q.own_maps)
            if (std::string s = story::quest_name_of_map(text(all.maps[m].name_text)); !s.empty()) return s;
        return {};
    }
    void quest_row(Kind k, const char* label, uint32_t place, std::string note = {}) {
        const story::Quest& q = f_.stories->quests[place];
        if (q.choice != story::Choice::None) add_words(note, std::string("only after choosing ") + story::choice_name(q.choice));
        bool guess = false;
        const std::string name = quest_name(place, guess);
        if (OneRow* r = thing(k, label, kQuestType, q.id, std::move(note), q.name_text); r && !name.empty()) r->text = guess ? "~ " + name : name;
    }
    void map_row(const char* label, uint32_t place, std::string note = {}) {
        const story::Map& m = f_.stories->maps[place];
        thing(Kind::World, label, kMapType, m.id, std::move(note), m.name_text, m.picture);
    }
    void quest(uint32_t id) {
        for (const Kind k : {Kind::About, Kind::Looks, Kind::From, Kind::For, Kind::World}) wait(k, P::Stories);
        const uint32_t place = f_.stories ? f_.stories->find_quest(id) : story::kNone;
        if (place == story::kNone) return;
        there();
        const story::Stories& all = *f_.stories;
        const story::Quest& q = all.quests[place];
        bool guess = false;
        p_.name = quest_name(place, guess);
        if (p_.name.empty()) p_.locked = locked(q.name_text);
        else if (guess) about("Name", "It is called like its map here. Its own name is locked or missing.", true);
        if (q.story != story::kNone) {
            const story::Story& s = all.stories[q.story];
            p_.line = shown(kStoryType, s.id, s.name_text);
            std::string season = s.season == story::kNone ? "" : text(all.seasons[s.season].name_text);
            if (season == p_.line) season.clear();
            thing(Kind::From, "Story", kStoryType, s.id, std::move(season), s.name_text, s.picture);
            if (q.act != story::kNone && q.act < s.acts.size()) about("Chapter", text(s.acts[q.act].name_text));
        }
        if (q.level) add_words(p_.line, "level " + std::to_string(q.level)), about("Level", std::to_string(q.level));
        if (q.choice != story::Choice::None) about("Only for", std::string("players who chose ") + story::choice_name(q.choice));
        own_file(all.picture_of(q));
        for (const story::Step& s : q.steps) {
            about("Step", text(s.active_text));
            for (const story::Goal& g : s.goals) about("Goal", text(g.text));
            if (s.map != story::kNone) map_row("Takes place in", s.map);
        }
        for (const uint32_t m : q.own_maps) map_row("Takes place in", m, "a map of its own");
        for (const uint32_t b : q.before) quest_row(Kind::From, "Comes after", b);
        for (const uint32_t b : q.unlocked_by) quest_row(Kind::From, "Opened by", b);
        for (const uint32_t n : q.next) quest_row(Kind::For, "Leads to", n);
        for (const story::Letter& l : q.letters) {
            const std::string title = text(l.title_text), from = text(l.from_text);
            about("Letter", (title.empty() ? "A letter" : title) + (from.empty() ? "" : " from " + from));
        }
    }
    void the_story(uint32_t id) {
        for (const Kind k : {Kind::About, Kind::Looks, Kind::For}) wait(k, P::Stories);
        const uint32_t place = f_.stories ? f_.stories->find_story(id) : story::kNone;
        if (place == story::kNone) return;
        there();
        const story::Story& s = f_.stories->stories[place];
        called(s.name_text);
        if (s.season != story::kNone) p_.line = text(f_.stories->seasons[s.season].name_text);
        about("Text", text(s.about_text)), about("When", text(s.when_text)), about("Needs", text(s.need_text));
        if (s.level) about("Level", std::to_string(s.level));
        about("Only for", story::race_name(s.race));
        own_file(s.picture);
        for (const uint32_t q : s.quests) quest_row(Kind::For, "Quest", q);
    }

    // --------------------------------------------------------- maps --

    void map(uint32_t id) {
        if (const format::MapName* m = ask_.maps ? ask_.maps->by_id(id) : nullptr) {
            there();
            p_.line = m->type <= 0xff ? format::map_type_name(static_cast<uint8_t>(m->type)) : "";
            about("Code name", m->codename);
            if (m->file_id) {
                p_.map = m->file_id;
                own_file(m->file_id);
                OneRow r;
                r.label = "Map window", r.text = "Show the whole map", r.opens = OneRow::Opens::Map, r.file = m->file_id;
                add(Kind::World, std::move(r));
                for (const format::MapName* other : ask_.maps->by_file(m->file_id)) thing(Kind::World, "Same ground", kMapType, other->map_id);
            }
        }
        wait(Kind::World, P::Markers);
        if (f_.markers)
            for (const format::MarkerMap& mm : f_.markers->maps)
                if (mm.map_id == id) markers(mm);
        wait(Kind::For, P::Stories);
        if (f_.stories)
            for (uint32_t i = 0; i < f_.stories->maps.size(); ++i)
                if (f_.stories->maps[i].id == id) story_map(i);
        p_.notes.emplace_back("Which creatures stand here is not in the game files. The game's server decides that.");
    }
    void markers(const format::MarkerMap& mm) {
        there();
        std::array<size_t, format::kMarkerKinds> count{};
        for (const uint32_t i : mm.markers) ++count[static_cast<size_t>(f_.markers->all[i].kind)];
        std::string words;
        for (size_t k = 0; k < count.size(); ++k)
            if (count[k]) add_words(words, many(count[k], format::marker_kind_name(static_cast<format::MarkerKind>(k)), format::marker_kind_name(static_cast<format::MarkerKind>(k), true)));
        about("On it", words);
        for (const uint32_t i : mm.markers) {
            const format::MapMarker& x = f_.markers->all[i];
            OneRow r;
            r.label = format::marker_kind_name(x.kind), r.text = x.name;
            if (r.text.empty()) r.text = r.label + (x.id ? " " + std::to_string(x.id) : std::string()) + (x.locked ? " (name locked)" : "");
            if (x.level) r.note = "level " + std::to_string(x.level);
            r.icon = x.icon ? x.icon : format::marker_kind_icon(x.kind);
            if (format::marker_has_link(x.kind) && x.id) r.page = {favorite::kMapPoint, x.id}, shown_.insert(key(kPointType, x.id));
            else if (x.kind == format::MarkerKind::MasteryPoint && x.id) r.page = {favorite::kMasteryPoint, x.id}, shown_.insert(key(kMasteryPointType, x.id));
            if (mm.map_file) r.opens = OneRow::Opens::Map, r.file = mm.map_file, r.at = {{x.pos[0], x.pos[1], x.pos[2]}};
            add(Kind::World, std::move(r));
        }
    }
    void story_map(uint32_t place) {
        const story::Map& m = f_.stories->maps[place];
        there(), called(m.name_text), own_file(m.picture);
        if (m.instance) about("Kind", "Each player or party gets one of its own");
        for (uint32_t q = 0; q < f_.stories->quests.size(); ++q)
            for (const story::Step& s : f_.stories->quests[q].steps)
                if (s.map == place || std::ranges::find(s.inside, place) != s.inside.end()) {
                    quest_row(Kind::For, "Quest here", q);
                    break;
                }
        std::set<uint32_t> who;
        for (const uint32_t s : m.scenes)
            for (const story::Person& x : f_.stories->scenes[s].cast)
                if (x.creature && who.insert(x.creature).second) thing(Kind::For, "Talks here", kCreatureType, x.creature, "", x.creature_text);
    }
    void point(uint32_t id) {
        wait(Kind::World, P::Markers);
        if (const chat::LinkRow* r = link_row(kPointType, id))
            if (const char* what = chat::map_point_name(r->what)) p_.line = what;
        if (!f_.markers) return;
        for (const format::MarkerMap& m : f_.markers->maps)
            for (const uint32_t i : m.markers) {
                const format::MapMarker& x = f_.markers->all[i];
                if (x.id != id || !format::marker_has_link(x.kind)) continue;
                there();
                if (p_.name.empty()) p_.name = x.name, p_.locked = x.locked;
                p_.line = format::marker_kind_name(x.kind);
                if (!p_.picture) p_.picture = x.icon ? x.icon : format::marker_kind_icon(x.kind);
                spot("In the map", m.map_id, {x.pos[0], x.pos[1], x.pos[2]}, "");
            }
    }

    // ---------------------------------------------- transformations --

    void named(Kind k, const char* label, const transform::Named& n, std::string note = {}) {
        if (n) thing(k, label, n.type, n.id, std::move(note), n.text, n.icon);
    }
    void form(uint32_t id) {
        for (const Kind k : {Kind::About, Kind::Looks, Kind::Skills, Kind::From}) wait(k, P::Forms);
        if (!f_.forms) return;
        for (const transform::Transformation& t : f_.forms->list) {
            if (t.number != id) continue;
            there();
            if (!t.buff_common) called(t.buff.text);
            called(t.creature.text);
            if (!t.causes.empty()) called(t.causes.front().what.text);
            if (p_.name.empty()) p_.name = t.given;
            named(Kind::Looks, "Turns into", t.creature);
            own_file(t.body);
            if (!t.body && !t.look.empty()) {
                p_.made.emplace();
                p_.made->kind = collect::Kind::Mini, p_.made->id = id, p_.made->look = t.look, p_.made->no_model = collect::NoModel::Dressed;
            }
            if (t.size != 1) about("Size", number_text(t.size) + " times its model");
            for (const transform::WornItem& w : t.worn) named(Kind::Looks, "Wears", w.item);
            for (const transform::Named& w : t.weapons) named(Kind::Looks, "Holds", w);
            for (const transform::BarSkill& s : t.skills) named(Kind::Skills, "Skill", s.skill, s.key ? "key " + std::to_string(s.key % 10) + (s.other ? ", also" : "") : "");
            named(Kind::Skills, "Its effect", t.buff);
            for (const transform::Cause& c : t.causes) {
                named(Kind::From, transform::kind_name(c.kind), c.what, c.rule);
                named(Kind::From, "Comes with", c.item);
            }
        }
    }
    void forms_of(uint32_t type, uint32_t id) {
        if (type != kItemType && type != kSkillType && type != kCreatureType && type != kNoveltyType && type != kMountSkinType) return;
        wait(Kind::For, P::Forms);
        if (!f_.forms) return;
        const auto me = [&](const transform::Named& n) { return n && n.type == type && n.id == id; };
        for (const transform::Transformation& t : f_.forms->list) {
            const char* label = nullptr;
            if (me(t.creature)) label = "A form players take";
            else if (std::ranges::any_of(t.causes, [&](const transform::Cause& c) { return me(c.what) || me(c.item); })) label = "Turns one into";
            else if (std::ranges::any_of(t.skills, [&](const transform::BarSkill& s) { return me(s.skill); })) label = "Skill of the form";
            if (label) thing(Kind::For, label, transform::kType, t.number, "", t.buff_common || !t.buff ? t.creature.text : t.buff.text, t.buff.icon);
        }
    }

    // ------------------------------------------------------- the web --

    static bool known_kind(uint32_t type) { return page_of_content(type, 1).kind != page::kContent && type != cschema::kGadgetType; }

    void web(uint32_t type, uint32_t id) {
        wait(Kind::Files, P::Web), wait(Kind::Object, P::Web);
        if (type == kItemType) wait(Kind::From, P::Web);
        if (!f_.web || !f_.web->store) return;
        const ObjectWeb& w = *f_.web;
        const uint32_t me = w.find(type, id);
        if (me == ObjectWeb::kNone) return;
        there();
        const cschema::ContentObjectStore& all = *w.store;
        const auto label = all.label(me);
        OneRow r;
        r.label = "This object", r.text = label.name.empty() ? p_.number : std::string(label.name), r.note = std::string(all.folder_path(all.folder_of(me)));
        r.opens = OneRow::Opens::Object, r.object = all.id(me);
        add(Kind::Object, std::move(r));
        std::vector<uint32_t> files = all.files(me);
        for (const uint32_t part : all.parts(me))
            for (const uint32_t file : all.files(part)) files.push_back(file);
        if (type == cschema::kGadgetType) {
            if (p_.name.empty() && all.name_proven(me)) p_.name = std::string(label.name);
            for (const uint32_t file : files)
                if (const auto* kinds = w.gadgets.find(file)) p_.line = cschema::gadget_label(*kinds);
        }
        for (const uint32_t file : files) own_file(file);
        dressed(type, me);
        if (type == kItemType) boxes(me);
        // First what has a name people know, then the rest.
        std::vector<std::pair<uint32_t, const char*>> rest;
        const auto rows = [&](std::span<const uint32_t> list, const char* how) {
            for (const uint32_t o : list) {
                const uint32_t ot = all.type(o);
                const auto oid = ObjectWeb::number(all, o);
                if (ot == kBoxType && type == kItemType) continue;   // boxes() says it in words
                if (!oid || (!known_kind(ot) && !cmap::named_kind(ot))) rest.emplace_back(o, how);
                else if (!shown_.contains(key(ot, *oid))) thing(Kind::Object, how, ot, *oid, page_word(page_of_content(ot, *oid)));
            }
        };
        rows(w.names(me), "It names"), rows(w.named_by(me), "Named by");
        for (const auto& [o, how] : rest) object_row(how, o);
    }
    // An object that only the content tree shows.
    void object_row(const char* label, uint32_t o) {
        const cschema::ContentObjectStore& all = *f_.web->store;
        const auto l = all.label(o);
        OneRow r;
        r.label = label, r.note = cschema::content_type_label(all.type(o));
        r.text = l.name.empty() ? r.note : std::string(l.name);
        r.opens = OneRow::Opens::Object, r.object = all.id(o);
        if (const auto id = ObjectWeb::number(all, o)) r.page = page_of_content(all.type(o), *id);
        add(Kind::Object, std::move(r));
    }
    // A creature without a model of its own: a body the game dresses.
    void dressed(uint32_t type, uint32_t me) {
        if (type != kCreatureType || p_.model || p_.made) return;
        const cschema::ContentObjectId at = f_.web->store->id(me);
        for (const auto& pack : f_.packs)
            if (pack && pack->file_id == at.pack_file_id)
                if (const cntc::Object* o = pack->object_at(at.offset)) {
                    p_.made.emplace();
                    p_.made->kind = collect::Kind::Mini, p_.made->id = o_.id, p_.made->creature = o_.id, p_.made->no_model = collect::NoModel::Dressed;
                    p_.made->look.assign(pack->content.begin() + o->begin, pack->content.begin() + o->end);
                }
    }
    // What a container holds is an object of its own between the two items.
    void boxes(uint32_t me) {
        const ObjectWeb& w = *f_.web;
        const cschema::ContentObjectStore& all = *w.store;
        const auto row = [&](Kind k, const char* label, uint32_t o) {
            if (const auto id = all.data_id(o); id && o != me && known_kind(all.type(o))) thing(k, label, all.type(o), *id);
        };
        for (const uint32_t box : w.names(me))
            if (all.type(box) == kBoxType)
                for (const uint32_t in : w.names(box)) row(Kind::For, "Holds", in);
        for (const uint32_t box : w.named_by(me))
            if (all.type(box) == kBoxType)
                for (const uint32_t from : w.named_by(box)) row(Kind::From, "Comes out of", from);
    }

    // The maps that place its model, as far as the index knows.
    void places() {
        if (!p_.model || !ask_.placed || o_.type == kCreatureType || o_.type == kSkillType) return;
        maps_of(p_.model, o_.type == cschema::kGadgetType ? "Its model stands in" : "The same model stands in");
    }
    void maps_of(uint32_t model, const char* label) {
        size_t all = 0;
        const auto maps = ask_.placed(model, all);
        for (const auto& [file, times] : maps) {
            OneRow r;
            r.label = label, r.opens = OneRow::Opens::Map, r.file = file, r.note = many(times, "time", "times");
            r.text = ask_.maps ? ask_.maps->file_label(file) : std::string();
            if (r.text.empty()) r.text = "Map file " + std::to_string(file);
            if (ask_.maps && !ask_.maps->by_file(file).empty()) r.page = {page::kMap, ask_.maps->by_file(file).front()->map_id};
            add(Kind::World, std::move(r));
        }
        if (all > maps.size()) at(Kind::World).more += all - maps.size();
    }

    // ------------------------------------------------------- a file --

    void file(uint32_t id) {
        const FileWord w = word(id);
        p_.there = w.sort != FileSort::Gone;
        p_.number = "File " + std::to_string(id);
        p_.line = w.word;
        const std::string called = ask_.file_name ? ask_.file_name(id) : std::string();
        if (!called.starts_with("~")) p_.name = called;
        else if (const size_t from = called.find_first_not_of("~ "); from != std::string::npos) about("Likely", called.substr(from), true);
        if (w.sort == FileSort::Picture) p_.picture = id;
        if (w.sort == FileSort::Model) p_.model = id;
        if (w.sort == FileSort::Map) p_.map = id;
        if (p_.there) file_row(Kind::Files, "This file", id, w.word);
        if (ask_.names_files)
            for (const uint32_t other : ask_.names_files(id))
                if (const FileWord x = word(other); other != id && x.sort != FileSort::Gone) file_row(Kind::Files, "It names", other, x.word);
        if (ask_.content_map) {
            for (const cmap::ContentRef& r : cmap::users_of(id)) thing(Kind::For, page_word(page_of_content(r.type, r.id)).c_str(), r.type, r.id);
            if (w.sort == FileSort::Model)
                if (const cmap::ModelSound s = cmap::sound_of_model(id); s.script) file_row(Kind::Sounds, "Sounds that go with it", s.script, "named by: " + cschema::content_type_label(s.content_type));
        }
        wait(Kind::For, P::Packs);
        if (f_.skills)
            for (const skillfx::BookSkill& b : f_.skills->skills)
                if (std::ranges::any_of(b.parts, [&](const skillfx::SkillPart& s) { return s.model == id || s.sound == id || s.picture == id; })) thing(Kind::For, "Effect of the skill", kSkillType, b.id);
        wait(Kind::Object, P::Web);
        if (f_.web && f_.web->store) {
            const cschema::ContentObjectStore& all = *f_.web->store;
            if (const auto* kinds = f_.web->gadgets.find(id)) about("In the world", cschema::gadget_label(*kinds));
            std::set<uint32_t> once;
            for (const uint32_t o : all.users_of(id)) {
                const uint32_t top = all.top(o) == ObjectWeb::kNone ? o : all.top(o);
                if (!once.insert(top).second) continue;
                const auto oid = ObjectWeb::number(all, top);
                if (oid && shown_.contains(key(all.type(top), *oid))) continue;
                if (oid && known_kind(all.type(top))) thing(Kind::For, page_word(page_of_content(all.type(top), *oid)).c_str(), all.type(top), *oid);
                else object_row("Used by", top);
            }
        }
        if (w.sort == FileSort::Model && ask_.placed) maps_of(id, "Stands in");
    }

    // -------------------------------------------------------- the end --

    void finish() {
        for (const uint32_t file : looks_) {
            const FileWord w = word(file);
            if (w.sort == FileSort::Picture && !p_.picture) p_.picture = file;
            if (w.sort == FileSort::Model && !p_.model) p_.model = file;
            if (w.sort != FileSort::Gone) file_row(Kind::Files, w.word.c_str(), file, "of its look");
        }
        if (p_.model) {
            p_.made.reset();
            if (ask_.content_map && at(Kind::Sounds).rows.empty() && o_.is)
                if (const cmap::ModelSound s = cmap::sound_of_model(p_.model); s.script) file_row(Kind::Sounds, "Its model's sounds", s.script, "", true);
        }
        p_.sure = !o_.is || f_.all();
        if (!p_.sure) p_.there = true;
        p_.title = p_.name.empty() ? p_.number : p_.name;
        if (o_.is && (o_.type == kItemType || o_.type == kSkinType))
            p_.notes.emplace_back("What drops it and which vendor sells it are not in the game files. The game's server decides that.");
        p_.wiki.name = p_.name;
        if (favorite_home(t_.kind) != FavoriteHome::Nowhere) p_.star = favorite_thing(t_.kind.c_str(), t_.id, p_.name, p_.picture);
        // With the tree read, a row without a window of its own still leads to its object.
        if (f_.web && f_.web->store)
            for (OneSection& s : s_)
                for (OneRow& r : s.rows) {
                    if (r.opens != OneRow::Opens::Nothing || !r.page) continue;
                    const PageObject x = object_of(r.page);
                    if (const uint32_t o = x.is ? f_.web->find(x.type, x.id) : ObjectWeb::kNone; o != ObjectWeb::kNone) r.opens = OneRow::Opens::Object, r.object = f_.web->store->id(o);
                }
        for (OneSection& s : s_)
            if (!s.rows.empty() || s.waits) p_.sections.push_back(std::move(s));
    }

    PageThing t_;
    PageObject o_;
    const OneFacts& f_;
    const OneAsk& ask_;
    OnePage p_;
    std::array<OneSection, kSections> s_;
    std::set<uint64_t> shown_;      // things that have a row
    std::set<uint32_t> own_;        // the files that are listed
    std::vector<uint32_t> looks_;   // the files of what an item looks like
};

} // namespace

const char* section_title(OneSection::Kind kind) {
    static constexpr const char* k[] = {"What it is", "How it looks", "Sounds", "Skills and moves", "Where it comes from", "What it is for", "Where it is in the world", "Files", "In the content tree"};
    static_assert(std::size(k) == kSections);
    return k[static_cast<size_t>(kind)];
}
const char* section_key(OneSection::Kind kind) {
    static constexpr const char* k[] = {"about", "looks", "sounds", "skills", "from", "for", "world", "files", "object"};
    static_assert(std::size(k) == kSections);
    return k[static_cast<size_t>(kind)];
}

const OneSection* OnePage::section(OneSection::Kind kind) const {
    const auto it = std::ranges::find(sections, kind, &OneSection::kind);
    return it == sections.end() ? nullptr : &*it;
}
bool OnePage::waits() const { return std::ranges::any_of(sections, &OneSection::waits); }

OnePage make_one_page(const PageThing& thing, const OneFacts& facts, const OneAsk& ask) { return Maker(thing, facts, ask).make(); }

std::string one_page_text(const OnePage& page) {
    std::string s = page.title + "\n";
    if (!page.line.empty()) s += page.line + "\n";
    s += page.number + (page.link.empty() ? "" : "  " + page.link) + "\n";
    for (const OneSection& x : page.sections) {
        if (x.rows.empty()) continue;
        s += "\n" + x.title + "\n";
        for (const OneRow& r : x.rows) s += "  " + r.label + ": " + (r.guess && !r.text.starts_with("~") ? "~ " : "") + r.text + (r.note.empty() ? "" : " (" + r.note + ")") + "\n";
        if (x.more) s += "  and " + std::to_string(x.more) + " more\n";
    }
    for (const std::string& n : page.notes) s += "\n" + n + "\n";
    return s;
}

// ----------------------------------------------------------- the search --

std::vector<OneFound> find_one_page(const std::string& typed, const cmap::ContentTextNames& names, const format::MapNames* maps, const std::function<bool(uint32_t file)>& is_file,
                                    const std::function<std::string(uint32_t type, uint32_t id)>& name, size_t most) {
    std::vector<OneFound> out;
    const LinkSearch ask = parse_link_search(typed);
    const auto called = [&](uint32_t type, uint32_t id) {
        if (type == kMapType) {
            const format::MapName* m = maps ? maps->by_id(id) : nullptr;
            return m ? m->name : std::string();
        }
        std::string s = name ? name(type, id) : std::string();
        return s.empty() ? names.name(type, id) : s;
    };
    const auto has = [&](const PageThing& t) { return std::ranges::any_of(out, [&](const OneFound& f) { return f.thing == t; }); };
    const auto put = [&](const PageThing& t, std::string n) {
        if (out.size() >= most || has(t)) return;
        const PageObject o = object_of(t);
        out.push_back({t, std::move(n), page_word(t) + " " + (o.is ? std::to_string(o.id) : std::to_string(t.id))});
    };
    if (ask.by == LinkSearch::By::Link && ask.kind >= 0) {
        const uint32_t type = chat::link_kinds()[static_cast<size_t>(ask.kind)].type;
        put(page_of_content(type, ask.id), called(type, ask.id));
        return out;
    }
    if (ask.by != LinkSearch::By::Words && ask.by != LinkSearch::By::Id) return out;

    std::string whole;
    std::vector<std::string> words = ask.words;
    if (ask.by == LinkSearch::By::Id) {
        words = {std::to_string(ask.id)};
        if (ask.id && is_file && is_file(ask.id)) put({character::kFileKind, ask.id}, "");
        // The kinds people look up first, then every other one that has a name with this number.
        constexpr uint32_t kFirst[] = {kItemType, kSkinType, kSkillType, kTraitType, kCreatureType, kAchievementType, kRecipeType, kOutfitType, kMiniType, kMountSkinType, kGliderSkin,
                                       kNoveltyType, kTitleType, kQuestType, kStoryType, kMapType, kPointType};
        for (const uint32_t type : kFirst)
            if (std::string n = called(type, ask.id); !n.empty()) put(page_of_content(type, ask.id), std::move(n));
        names.each([&](uint32_t type, uint32_t id, const std::string& n) {
            if (id == ask.id) put(page_of_content(type, id), n);
        });
        // A number without a name is still worth a look.
        for (const uint32_t type : {kItemType, kSkinType, kSkillType, kTraitType, kCreatureType, kAchievementType, kRecipeType, kQuestType}) put(page_of_content(type, ask.id), "");
    }
    for (const std::string& w : words) add_words(whole, w, " ");
    if (whole.empty()) return out;

    // Names: whole ones, then those that begin so, then the rest; short ones first.
    struct Hit {
        int rank = 0, odd = 0;   // odd: a kind few people know
        size_t length = 0;
        std::string name;
        PageThing thing;
        auto order() const { return std::tie(rank, odd, length, name, thing.kind, thing.id); }
    };
    std::vector<Hit> hits;
    const auto look = [&](uint32_t type, uint32_t id, const std::string& n) {
        std::string low = n;
        for (char& c : low)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        for (const std::string& w : words)
            if (low.find(w) == std::string::npos) return;
        const int rank = low == whole ? 0 : low.starts_with(whole) ? 1 : low.find(" " + whole) != std::string::npos ? 2 : 3;
        PageThing t = page_of_content(type, id);
        hits.push_back({rank, t.kind == page::kContent, n.size(), n, std::move(t)});
    };
    names.each(look);
    if (maps)
        for (const format::MapName& m : maps->maps())
            if (!m.name.empty()) look(kMapType, m.map_id, m.name);
    const size_t take = std::min(most, hits.size());
    std::ranges::partial_sort(hits, hits.begin() + static_cast<std::ptrdiff_t>(take), [](const Hit& a, const Hit& b) { return a.order() < b.order(); });
    for (size_t i = 0; i < take; ++i) put(hits[i].thing, hits[i].name);
    return out;
}

} // namespace castlemist::ui::shell
