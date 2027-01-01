/// @file
/// @brief The Character Ripper's "Dress up" page (castlemist/ui/shell_dress.h).

#include "castlemist/ui/shell_dress.h"

#include "detail/app_state.h"
#include "detail/dye_list.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>

#include <nlohmann/json.hpp>

#include "castlemist/character/guild_emblem.h"
#include "castlemist/character/gw2_api.h"
#include "castlemist/character/key_source.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/research.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui::shell {
namespace {

namespace ar = castlemist::armor;
namespace ce = castlemist::ui::char_editor;
namespace ch = castlemist::character;
namespace rp = castlemist::ripper;
using Slot = castlemist::render::character::Slot;

constexpr int kCompositeJob = 1;

bool have_dat() { return g_app && g_app->dat_loaded; }
bool have_map() { return !content_map_building() && content_map_current(); }

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::string lower(const std::string& s) {
    std::wstring w = utf8_to_wide(s);
    if (!w.empty()) CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return wide_to_utf8(w);
}

uint32_t packed(const std::array<uint8_t, 3>& c) { return uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | c[2]; }

std::string name_of(uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); }

// Character Creation's slots for one of ours.
uint32_t wardrobe_mask(std::string_view key) {
    static const std::map<std::string_view, Slot> kSlots = {
        {"Helm", Slot::Head},     {"Shoulders", Slot::Shoulders}, {"Coat", Slot::Chest},    {"Gloves", Slot::Gloves},
        {"Leggings", Slot::Legs}, {"Boots", Slot::Boots},         {"Backpack", Slot::Back}, {"Outfit", Slot::Outfit}};
    const auto bit = [](Slot s) { return 1u << static_cast<int>(s); };
    if (const auto it = kSlots.find(key); it != kSlots.end()) return bit(it->second);
    if (key == ar::kInfusionSlot) return ce::kInfusionBit;
    if (key == "WeaponA2" || key == "WeaponB2") return bit(Slot::OffHand) | bit(Slot::Shield);
    return bit(Slot::MainHand);
}

// What an account has unlocked.
struct Owned {
    std::set<uint32_t> skins, outfits;
};
// By the key's hash, never by the key; for this run of the app only.
std::map<std::string, std::shared_ptr<const Owned>>& owned_cache() {
    static std::map<std::string, std::shared_ptr<const Owned>> cache;
    return cache;
}

std::set<uint32_t> ids_of(const std::string& body) {
    std::set<uint32_t> out;
    for (const auto& id : nlohmann::json::parse(body)) out.insert(id.get<uint32_t>());
    return out;
}

} // namespace

struct DressTool::Impl {
    Host host;
    std::shared_ptr<const composite::Composite> comp;
    std::string comp_dat, comp_error;
    uint64_t comp_gen = 0;   // archive_generation(): an update keeps the path
    std::string race;   // the wardrobe's
    bool loading = false;
    std::shared_ptr<const Owned> owned;
    ToolWorker worker;   // last: its results use everything above

    std::function<std::string(uint32_t)> infusion_name;
    ar::DressSource source() const {
        ar::DressSource s = ar::dress_source(comp.get(), name_of);
        s.infusion_name = infusion_name;
        return s;
    }
};

DressTool::DressTool(Host host) : impl_(std::make_unique<Impl>()) {
    impl_->host = std::move(host);
    impl_->infusion_name = [this](uint32_t item) { return infusion_name(item); };
}
DressTool::~DressTool() = default;

void DressTool::say(std::string note) {
    note_ = std::move(note);
    emit(Note);
}

bool DressTool::ready() const { return impl_->comp && impl_->comp_gen == archive_generation() && have_map(); }

bool DressTool::ready_now() {
    if (!ready()) ensure();
    return ready();
}

std::string DressTool::race() const { return worn_ ? worn_->race + " " + worn_->gender : std::string(); }

void DressTool::set_character(const ch::CharacterManifest* worn) {
    const bool same = !worn || worn->name == who_;
    if (worn) worn_ = *worn;
    else worn_.reset();
    asked_.clear();
    impl_->comp_error.clear();   // try again
    if (!same) {
        who_ = worn->name;
        look_ = saved_ = {};
        look_name_.clear();
        note_.clear();
        channel_ = -1;
        owned_only_ = false;   // the key can be another
        impl_->owned.reset();
    }
    dressed_ = {};
    if (worn_) dressed_.manifest = dressed_.under = *worn_;
    if (worn_ && look_.infusion && *look_.infusion == worn_->infusion) look_.infusion.reset();
    if (worn_ && look_.emblem && *look_.emblem == worn_->emblem) look_.emblem.reset();
    if (page_open_ || !look_.empty()) ensure();
    if (ready() && worn_) {
        // Against what this tab wears: a skin that is on anyway is no change.
        const ch::DressLook had = look_;
        for (const auto& [slot, c] : had.slots)
            if (c.skin && slot != ar::kOutfitSlot) ar::pick_skin(look_, *worn_, slot, *c.skin, impl_->source());
    }
    refresh(All);
}

void DressTool::open() {
    page_open_ = true;
    impl_->comp_error.clear();   // try again
    ensure();
}

// Reads what is still missing: the Composite, then the wardrobe for this race.
void DressTool::ensure() {
    Impl& im = *impl_;
    if (!worn_ || !have_dat()) return;
    const std::string dat = g_app->data_gw2.file_info.file_path;
    const uint64_t gen = archive_generation();
    if (im.comp_dat != dat || im.comp_gen != gen) {
        im.comp.reset();
        im.comp_error.clear();
        im.comp_dat = dat;
        im.comp_gen = gen;
        im.loading = false;
        im.race.clear();
        wardrobe_.reset();
        all_dyes_.clear();
        shown_dyes_.clear();
        find();
    }
    if (all_dyes_.empty() && have_map())
        if (const cmap::Palette* p = rp::dye_palette()) {
            for (const cmap::PaletteColor* c : dyes_by_colour(*p)) {
                const std::string n = rp::color_name(c->id);
                all_dyes_.push_back({c->id, packed(rp::dye_swatch(*p, *c, 0)), n.empty() ? "Dye " + std::to_string(c->id) : n});
            }
            shown_dyes_ = all_dyes_;
            emit(Palette | Dyes);
        }
    if (!im.comp) {
        if (im.loading || !im.comp_error.empty()) return;
        im.loading = true;
        // Its own handle: the worker's is by path, so it would read an updated file with the old tables.
        im.worker.post(kCompositeJob, {}, [this, dat, gen](Gw2Dat*) -> ToolWorker::Done {
            std::string error;
            std::shared_ptr<const composite::Composite> comp;
            try {
                Gw2Dat archive;
                load_dat_file(archive, dat);
                if (auto c = rp::load_composite(archive, &error)) comp = std::make_shared<composite::Composite>(std::move(*c));
            } catch (const std::exception& e) {
                error = std::string("Gw2.dat cannot be opened: ") + e.what();
            }
            return [this, dat, gen, comp = std::move(comp), error = std::move(error)] {
                if (impl_->comp_dat != dat || impl_->comp_gen != gen) return;
                impl_->loading = false;
                impl_->comp = comp;
                if (!comp) {
                    impl_->comp_error = error;
                    return say("The game's pieces could not be read: " + error);
                }
                ensure();
                refresh(All);
                if (!look_.empty()) look_done();
            };
        });
        return;
    }
    if (!page_open_) return;
    if (!wardrobe_) {
        wardrobe_ = std::make_unique<ce::CharWardrobe>(g_app->data_gw2);
        wardrobe_->on_rows = [this] { find(); };
        wardrobe_->on_icons = [this](const std::vector<uint32_t>&) { emit(Icons); };
    }
    if (const std::string race = worn_->race + worn_->gender; race != im.race) {
        im.race = race;
        const composite::CompositeRace* r = im.comp->race(race);
        wardrobe_->load(r ? std::optional(ce::wardrobe_pieces(*im.comp, *r)) : std::nullopt);
    }
}

// The character in the look, worked out again; what could not be put on is told.
void DressTool::refresh(unsigned changes) {
    asked_.clear();   // a question is about the look as it was
    if (worn_ && ready()) {
        dressed_ = ar::dress(*worn_, look_, impl_->source(), look_name_);
        if (!dressed_.notes.empty()) {
            note_.clear();
            for (const std::string& n : dressed_.notes) note_ += (note_.empty() ? "" : " ") + n;
            changes |= Note;
        }
    }
    if (changes & Skins) find();
    emit(changes);
}

void DressTool::look_done() {
    if (ready() && on_look) on_look();
}

std::string DressTool::blocker() {
    if (look_.empty() || ready_now()) return {};
    return impl_->comp_error.empty() ? "The look is still loading. Try again in a moment."
                                     : "The look cannot be put on: " + impl_->comp_error;
}

// ---- slots -----------------------------------------------------------------------------

std::vector<DressTool::SlotRow> DressTool::slots() const {
    std::vector<SlotRow> out;
    const auto dots = [this](const std::vector<ch::ManifestDye>& dyes, std::vector<uint32_t>& rgb) {
        for (const ch::ManifestDye& d : dyes) {
            const auto it = std::find_if(all_dyes_.begin(), all_dyes_.end(), [&](const DyeCell& c) { return c.id == d.color_id; });
            if (it != all_dyes_.end()) rgb.push_back(it->rgb);
            else if (d.known) rgb.push_back(packed(d.rgb));
        }
    };
    for (const ar::DressSlot& s : ar::kDressSlots) {
        SlotRow r;
        r.label = s.label;
        r.changed = worn_ && look_.slots.count(s.key) != 0;
        if (std::string_view(s.key) == ar::kOutfitSlot) {
            const uint32_t id = outfit();
            r.empty = !id;
            if (id) r.skin = name_of(cmap::CONTENT_TYPE_OUTFIT, id);
            if (id && r.skin.empty()) r.skin = "Outfit " + std::to_string(id);
            if (!dressed_.outfit.empty()) dots(dressed_.outfit.front().dyes, r.dye_rgb);
        } else if (const ch::ManifestPiece* p = worn_ ? ar::worn_piece(dressed_.under, s.key) : nullptr) {
            r.skin = p->skin_name.empty() ? "Skin " + std::to_string(p->skin_id) : p->skin_name;
            dots(p->dyes, r.dye_rgb);
            r.covered = !dressed_.outfit.empty() && p->skin_type == "Armor";
        } else {
            r.empty = true;
        }
        out.push_back(std::move(r));
    }
    SlotRow r;
    r.label = ar::kInfusionSlot;
    r.changed = worn_ && look_.infusion;
    r.empty = !infusion();
    if (infusion()) r.skin = infusion_name(infusion());
    out.push_back(std::move(r));
    return out;
}

std::string DressTool::slot_label() const { return on_infusion() ? ar::kInfusionSlot : ar::kDressSlots[static_cast<size_t>(slot_)].label; }

void DressTool::select_slot(int index) {
    if (index < 0 || index > static_cast<int>(ar::kDressSlots.size()) || index == slot_) return;
    slot_ = index;
    asked_.clear();
    channel_ = -1;
    note_.clear();
    find();
    emit(Slots | Dyes | Note);
}

bool DressTool::slot_changed() const { return on_infusion() ? look_.infusion.has_value() : look_.slots.count(slot_key()) != 0; }

bool DressTool::slot_worn() const {
    if (on_infusion()) return infusion() != 0;
    return slot_key() == ar::kOutfitSlot ? outfit() != 0 : ar::worn_piece(dressed_.under, slot_key()) != nullptr;
}

WikiThing DressTool::wiki() const {
    if (!worn_) return {};
    if (on_infusion()) return infusion() ? WikiThing{WikiKind::Item, infusion(), name_of(cmap::CONTENT_TYPE_ITEM, infusion())} : WikiThing{};
    if (slot_key() == ar::kOutfitSlot) return outfit() ? WikiThing{WikiKind::Outfit, outfit(), name_of(cmap::CONTENT_TYPE_OUTFIT, outfit())} : WikiThing{};
    const ch::ManifestPiece* p = ar::worn_piece(dressed_.under, slot_key());
    return p ? WikiThing{WikiKind::Skin, p->skin_id, p->skin_name} : WikiThing{};
}

void DressTool::take_off() {
    if (!worn_ || !ready_now() || !slot_worn()) return;
    if (slot_key() == ar::kOutfitSlot) return set_outfit(0);
    if (on_infusion()) return set_infusion(0);
    ar::pick_skin(look_, *worn_, slot_key(), 0, impl_->source());
    note_.clear();
    refresh(All & ~Palette);
    look_done();
}

void DressTool::reset_slot() {
    if (!worn_ || !ready_now() || !slot_changed()) return;
    if (on_infusion()) return set_infusion(worn_->infusion);
    ar::reset_slot(look_, *worn_, slot_key(), impl_->source());
    note_.clear();
    refresh(All & ~Palette);
    look_done();
}

void DressTool::reset_all() {
    if (!worn_ || (look_.empty() && look_name_.empty())) return;
    look_ = saved_ = {};
    look_name_.clear();
    note_ = "Back to what the character really wears.";
    dressed_ = {};
    dressed_.manifest = dressed_.under = *worn_;
    refresh(All & ~Palette);
    if (on_look) on_look();
}

// ---- the outfit ------------------------------------------------------------------------

uint32_t DressTool::outfit() const { return look_.change(ar::kOutfitSlot).skin.value_or(0); }

void DressTool::set_outfit(uint32_t id) {
    if (!worn_ || id == outfit()) return;
    const ch::DressLook before = look_;
    ch::DressChange c = look_.change(ar::kOutfitSlot);
    c.skin = id ? std::optional(id) : std::nullopt;
    if (!id) c.dyes = {};
    look_.set(ar::kOutfitSlot, c);
    note_.clear();
    ensure();
    refresh(All & ~Palette);
    if (id && ready() && dressed_.outfit.empty()) {   // not for this race: the note says so
        look_ = before;
        const std::string why = note_;
        refresh(All & ~Palette);
        return say(why);
    }
    look_done();   // or when the pieces are read
}

void DressTool::set_outfit_helm(bool on) {
    if (on == look_.outfit_helm) return;
    look_.outfit_helm = on;
    refresh(Slots | Looks);
    if (outfit()) look_done();
}

// ---- the infusion ----------------------------------------------------------------------

std::string DressTool::infusion_name(uint32_t item) const {
    for (const ce::WardrobeRow& r : rows())
        if (r.infusion && r.skin == item) return r.name;
    const std::string n = name_of(cmap::CONTENT_TYPE_ITEM, item);   // the list is not there yet
    return n.empty() ? "Infusion " + std::to_string(item) : n;
}

uint32_t DressTool::infusion() const { return look_.infusion.value_or(worn_ ? worn_->infusion : 0); }

void DressTool::set_infusion(uint32_t item) {
    if (!worn_ || (item == infusion() && !(look_.infusion && item == worn_->infusion))) return;
    if (item == worn_->infusion) look_.infusion.reset();
    else look_.infusion = item;
    note_.clear();
    for (const ce::WardrobeRow& r : rows())
        if (item && r.infusion && r.skin == item) note_ = r.hint;
    refresh(Slots | Looks | Note);
    emit(Icons);   // the row that is on
    look_done();
}

// ---- the guild emblem ------------------------------------------------------------------

bool DressTool::takes_emblem() const { return worn_ && ch::shows_guild_emblem(dressed_.manifest); }

void DressTool::set_emblem(const ch::GuildEmblem& e) {
    if (!worn_ || !ready_now() || e == emblem()) return;
    if (e == worn_->emblem) look_.emblem.reset();
    else look_.emblem = e;
    note_.clear();
    refresh(Slots | Looks | Note);
    look_done();
}

void DressTool::reset_emblem() {
    if (worn_) set_emblem(worn_->emblem);
}

// ---- skins -----------------------------------------------------------------------------

const std::vector<ce::WardrobeRow>& DressTool::rows() const {
    static const std::vector<ce::WardrobeRow> kNone;
    return wardrobe_ ? wardrobe_->rows() : kNone;
}

void DressTool::find() {
    found_.clear();
    if (wardrobe_ && worn_) {
        const std::string key = slot_key();
        const bool outfits = key == ar::kOutfitSlot;
        for (uint32_t i : ce::find_in_wardrobe(rows(), wardrobe_mask(key), filter_)) {
            const ce::WardrobeRow& r = rows()[i];
            if (!outfits && !r.infusion && !ar::fits_slot(key, r.facts)) continue;
            if (!r.infusion && owned_only_ && impl_->owned && !(outfits ? impl_->owned->outfits : impl_->owned->skins).count(r.skin)) continue;
            found_.push_back(i);
        }
        const auto bundle = std::find_if(found_.begin(), found_.end(), [this](uint32_t i) { return ce::is_bundle(rows()[i].facts); });
        if (bundle != found_.end()) found_.insert(bundle, kBundlesHead);
    }
    emit(Skins);
}

bool DressTool::on_now(const ce::WardrobeRow& row) const {
    if (row.outfit) return outfit() == row.skin;
    if (row.infusion) return infusion() == row.skin;
    const ch::ManifestPiece* p = ar::worn_piece(dressed_.under, slot_key());
    return p && p->skin_id == row.skin;
}

void DressTool::set_filter(const std::string& text) {
    if (text == filter_) return;
    filter_ = text;
    find();
}

void DressTool::pick(int row) {
    if (!worn_ || !ready_now() || row < 0 || static_cast<size_t>(row) >= found_.size() || found_[static_cast<size_t>(row)] >= rows().size()) return;
    const ce::WardrobeRow& r = rows()[found_[static_cast<size_t>(row)]];
    if (!r.fits) return say(ce::wardrobe_name(r) + ": " + ce::wardrobe_detail(r, race()) + ".");
    if (on_now(r)) return;
    if (r.outfit) return set_outfit(r.skin);
    if (r.infusion) return set_infusion(r.skin);
    const auto before = look_.slots;
    const std::string key = slot_key();
    ar::pick_skin(look_, *worn_, key, r.skin, impl_->source());
    note_.clear();
    if (!dressed_.outfit.empty() && r.facts.type == cmap::SkinFacts::kArmor) note_ = "The outfit hides it. Take the outfit off to see it.";
    for (const auto& [slot, c] : look_.slots)
        if (slot != key && c.skin == 0u && (!before.count(slot) || before.at(slot) != c))
            note_ = std::string(ar::dress_label(slot)) + " is empty now: a two-handed weapon needs both hands.";
    refresh((All & ~(Palette | Skins)));
    emit(Icons);   // the row that is on
    look_done();
}

bool DressTool::need_names() const {
    return wardrobe_ && wardrobe_->state() == ce::CharWardrobe::State::NoNames && !wardrobe_->downloading();
}

void DressTool::download_names() {
    if (wardrobe_) wardrobe_->download_names();
}

std::string DressTool::skins_empty_text() const {
    if (!worn_) return "Pick a character first.";
    if (!have_dat()) return needs_dat();
    if (!impl_->comp_error.empty()) return "The game's pieces could not be read.";
    if (!wardrobe_) return "Making the list...";
    if (rows().empty()) return wardrobe_->note();
    if (on_infusion()) return "No infusion with this name.";
    if (owned_only_) return filter_.empty() ? "You own no skins for this slot." : "You own no skin with this name for this slot.";
    return "No skin with this name goes here.";
}

std::string DressTool::skins_count_text() const {
    if (rows().empty()) return {};
    const auto n = std::count_if(found_.begin(), found_.end(), [this](uint32_t i) {
        return i != kBundlesHead && !(rows()[i].infusion && !rows()[i].skin);   // "None" is no infusion
    });
    return std::to_string(n) + (on_infusion() ? " infusion" : " skin") + (n == 1 ? "" : "s");
}

void DressTool::set_owned_only(bool on) {
    Impl& im = *impl_;
    if (on == owned_only_ || owned_busy_) return emit(Skins);
    if (!on) {
        owned_only_ = false;
        note_.clear();
        emit(Note);
        return find();
    }
    std::string key = im.host.key ? im.host.key() : std::string();
    if (key.empty() || !im.host.http) {
        emit(Skins);
        return say("Fetch your characters first. Then castlemist knows which key to ask with.");
    }
    const std::string hash = rp::sha256_hex(reinterpret_cast<const uint8_t*>(key.data()), key.size());
    if (const auto it = owned_cache().find(hash); it != owned_cache().end()) {
        ch::secure_wipe(key);
        im.owned = it->second;
        owned_only_ = true;
        note_.clear();
        emit(Note);
        return find();
    }
    owned_busy_ = true;
    emit(Skins);
    say("Asking the game which skins you own...");
    im.worker.run([this, key = std::move(key), hash, who = worn_ ? worn_->name : std::string(), make = im.host.http]() mutable -> ToolWorker::Done {
        auto owned = std::make_shared<Owned>();
        std::string error;
        try {
            std::unique_ptr<ch::HttpClient> http = make();
            ch::Gw2Api api(*http, std::move(key));   // wiped with `api`
            const std::vector<std::string> can = api.token_info().permissions;
            if (std::find(can.begin(), can.end(), "unlocks") == can.end()) {
                error = "This API key may not see your skins. Make a new key with \"unlocks\" ticked at "
                        "account.arena.net/applications. Add it in Manage keys, then fetch your characters with it.";
            } else {
                owned->skins = ids_of(api.raw("/v2/account/skins"));
                owned->outfits = ids_of(api.raw("/v2/account/outfits"));
            }
        } catch (const std::exception& e) {
            error = std::string("The game did not say which skins you own: ") + e.what();
        }
        return [this, hash, who, owned, error] {
            owned_busy_ = false;
            if (error.empty()) owned_cache()[hash] = owned;
            if (worn_ && worn_->name == who && error.empty()) {
                impl_->owned = owned;
                owned_only_ = true;
            }
            say(error);
            find();
        };
    });
}

// ---- dyes ------------------------------------------------------------------------------

std::vector<DressTool::DyeBox> DressTool::dyes() const {
    std::vector<DyeBox> out(static_cast<size_t>(kAllChannels) + 1);
    const auto add = [&](const std::vector<ch::ManifestDye>& dyes) {
        for (const ch::ManifestDye& d : dyes) {
            if (d.slot < 0 || d.slot >= kAllChannels || out[static_cast<size_t>(d.slot)].used) continue;
            DyeBox& b = out[static_cast<size_t>(d.slot)];
            b.used = true;
            b.id = d.color_id;
            b.name = d.color_name.empty() ? "Dye " + std::to_string(d.color_id) : d.color_name;
            b.rgb = packed(d.rgb);
            for (const DyeCell& c : all_dyes_)
                if (c.id == d.color_id) b.name = c.name, b.rgb = c.rgb;
        }
    };
    if (slot_key() == ar::kOutfitSlot) {
        for (const ch::ManifestPiece& p : dressed_.outfit) add(p.dyes);
    } else if (const ch::ManifestPiece* p = ar::worn_piece(dressed_.under, slot_key())) {
        add(p->dyes);
    }
    DyeBox& all = out.back();
    all.name = "All";
    for (size_t c = 0; c + 1 < out.size(); ++c) all.used = all.used || out[c].used;
    if (channel_ >= 0) out[static_cast<size_t>(channel_)].picked = true;
    return out;
}

void DressTool::open_channel(int channel) {
    if (channel >= 0 && channel <= kAllChannels && channel != channel_ && !every_piece_ && !dyes()[static_cast<size_t>(channel)].used) return;
    channel_ = channel == channel_ || channel < 0 || channel > kAllChannels ? -1 : channel;
    emit(Dyes);
}

void DressTool::set_every_piece(bool on) {
    every_piece_ = on;
    emit(Dyes);
}

int DressTool::palette_current() const {
    if (channel_ < 0 || channel_ == kAllChannels) return -1;
    const DyeBox b = dyes()[static_cast<size_t>(channel_)];
    for (size_t i = 0; b.used && i < shown_dyes_.size(); ++i)
        if (shown_dyes_[i].id == b.id) return static_cast<int>(i);
    return -1;
}

void DressTool::set_dye_filter(const std::string& text) {
    if (text == dye_filter_) return;
    dye_filter_ = text;
    const std::string want = lower(trimmed(text));
    shown_dyes_.clear();
    for (const DyeCell& d : all_dyes_)
        if (want.empty() || lower(d.name).find(want) != std::string::npos) shown_dyes_.push_back(d);
    emit(Palette | Dyes);
}

void DressTool::pick_dye(int cell) {
    if (cell >= 0 && static_cast<size_t>(cell) < shown_dyes_.size()) set_dye(shown_dyes_[static_cast<size_t>(cell)].id);
}

void DressTool::own_color() { set_dye(ch::kDyeOwnColor); }

// The channel open (or all four), on the slot on show or on every piece.
void DressTool::set_dye(uint32_t color) {
    if (!worn_ || !ready_now() || channel_ < 0) return;
    const ch::DressLook before = look_;
    for (const ar::DressSlot& s : ar::kDressSlots) {
        if (!every_piece_ && s.key != slot_key()) continue;
        std::vector<const ch::ManifestPiece*> on;
        if (std::string_view(s.key) == ar::kOutfitSlot) {
            for (const ch::ManifestPiece& p : dressed_.outfit) on.push_back(&p);
        } else if (const ch::ManifestPiece* p = ar::worn_piece(dressed_.under, s.key)) {
            on.push_back(p);
        }
        std::array<bool, kAllChannels> has{};
        for (const ch::ManifestPiece* p : on)
            for (const ch::ManifestDye& d : p->dyes)
                if (d.slot >= 0 && d.slot < kAllChannels) has[static_cast<size_t>(d.slot)] = true;
        for (int c = 0; c < kAllChannels; ++c)
            if (has[static_cast<size_t>(c)] && (channel_ == kAllChannels || c == channel_)) ar::pick_dye(look_, *worn_, s.key, c, color);
    }
    if (look_ == before) return;
    note_.clear();
    refresh(Slots | Dyes | Looks | Note);
    look_done();
}

// ---- looks -----------------------------------------------------------------------------

// The file as it is now: another window may have saved since.
bool DressTool::open_store(ch::DressStore& store) {
    std::string error;
    if (store.load(ch::default_dress_file(), &error)) return true;
    say("Your looks cannot be read, and nothing was changed: " + error);
    return false;
}

bool DressTool::save_store(const ch::DressStore& store) {
    std::string error;
    if (store.save(ch::default_dress_file(), &error)) return true;
    say("Could not save: " + error);
    return false;
}

std::vector<std::string> DressTool::looks(std::string* error) const {
    ch::DressStore store;
    std::string why;
    const bool read = store.load(ch::default_dress_file(), &why);
    if (error) *error = read ? std::string() : "Your looks cannot be read: " + why;
    if (!worn_ || !read) return {};
    return store.names(worn_->name);
}

void DressTool::load_look(const std::string& name) {
    ch::DressStore store;
    asked_.clear();
    if (!worn_ || !open_store(store)) return;
    const std::optional<ch::DressLook> look = store.get(worn_->name, name);
    if (!look) return say("That look is gone.");
    look_ = saved_ = *look;
    look_name_ = name;
    note_ = "Wearing \"" + name + "\".";
    channel_ = -1;
    ensure();
    refresh(All & ~Palette);
    look_done();
}

void DressTool::save_look(const std::string& typed) {
    const std::string name = trimmed(typed), ask = "save " + name;
    if (!worn_) return say("Pick a character first.");
    if (look_.empty()) return say("Nothing is changed yet, so there is no look to save.");
    if (name.empty()) return say("Type a name for the look, then click Save.");
    ch::DressStore store;
    if (!open_store(store)) return;
    if (name != look_name_ && store.get(worn_->name, name) && asked_ != ask) {
        asked_ = ask;
        return say("There is a look called \"" + name + "\". Click Save again to replace it.");
    }
    asked_.clear();
    store.set(worn_->name, name, look_);
    if (!save_store(store)) return;
    look_name_ = name;
    saved_ = look_;
    note_ = "Saved \"" + name + "\".";
    refresh(Looks | Note);
}

void DressTool::rename_look(const std::string& typed) {
    const std::string name = trimmed(typed);
    asked_.clear();
    if (!worn_ || look_name_.empty()) return say("Pick a look first.");
    if (name.empty() || name == look_name_) return say("Type the new name, then click Rename.");
    ch::DressStore store;
    if (!open_store(store)) return;
    if (!store.rename(worn_->name, look_name_, name))
        return say(store.get(worn_->name, name) ? "There is a look called \"" + name + "\" already." : "That look is gone.");
    if (!save_store(store)) return;
    look_name_ = name;
    note_ = "Renamed to \"" + name + "\".";
    refresh(Looks | Note);
}

void DressTool::delete_look() {
    if (!worn_ || look_name_.empty()) return say("Pick a look first.");
    const std::string ask = "delete " + look_name_;
    if (asked_ != ask) {
        asked_ = ask;
        return say("Delete \"" + look_name_ + "\"? Click Delete again to delete it.");
    }
    asked_.clear();
    ch::DressStore store;
    if (!open_store(store)) return;
    store.remove(worn_->name, look_name_);
    if (!save_store(store)) return;
    note_ = "Deleted \"" + look_name_ + "\". The character still wears it. Reset all takes it off.";
    look_name_.clear();
    saved_ = {};
    refresh(Looks | Note);
}

} // namespace castlemist::ui::shell
