/// @file
/// @brief What the app gives the Skill preview (SkillTool::app_host): the archive, the names, a plain character and
///        plain weapons, the creatures, the sounds.

#include "castlemist/ui/shell_skills.h"

#include "detail/app_state.h"

#include <algorithm>
#include <filesystem>

#include "castlemist/armor/dress.h"
#include "castlemist/core/packfile.h"
#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/evade_times.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/npc/export.h"
#include "castlemist/ui/model_sounds.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_new_version.h"

namespace castlemist::ui::shell {

namespace ch = castlemist::character;

namespace {

/// Holds the shared content map while a thread reads it.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

// The plain human's clothes: a coat and leggings most players know.
constexpr uint32_t kPlainCoat = 1314, kPlainLeggings = 691;

armor::DressSource skin_source() {
    return armor::dress_source(nullptr, [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); });
}

std::vector<uint32_t> weapon_skins(uint8_t type) {
    std::vector<uint32_t> skins;
    for (const auto& [id, f] : cmap::skin_facts())
        if (f.type == cmap::SkinFacts::kWeapon && f.part == type) skins.push_back(id);
    std::ranges::sort(skins);
    return skins;
}

std::optional<ch::ManifestPiece> weapon_of_skin(const armor::DressSource& source, uint32_t id) {
    const auto s = source.skin(id);
    if (!s || s->files.size() < 2) return std::nullopt;   // a model and its icon
    ch::ManifestPiece p;
    p.slot = "WeaponA1";
    p.skin_id = id;
    p.skin_name = s->name;
    p.skin_type = "Weapon";
    p.file_ids = s->files;
    p.status = ch::PieceStatus::Ok;
    return p;
}

std::optional<ch::ManifestPiece> plain_weapon(uint8_t type) {
    // The oldest skin of that type with files.
    const armor::DressSource source = skin_source();
    for (const uint32_t id : weapon_skins(type))
        if (auto p = weapon_of_skin(source, id)) return p;
    return std::nullopt;
}

} // namespace

SkillSounds::Env game_sounds(const std::string& dat_path) {
    SkillSounds::Env env;
    env.open = []() -> std::unique_ptr<AudioSource> { return nullptr; };
    if (!dat_path.empty()) env.open = [dat_path] { return audio_dat_source(dat_path); };
    env.tpl = castlemist::tpl::get_or_auto_load();
    env.play = [](castlemist::snd::Pcm&& pcm) { castlemist::snd::play_voice(std::move(pcm)); };
    env.stop = [] { castlemist::snd::stop_voices(); };
    return env;
}

SkillTool::Who plain_person(const std::string& race, bool female) {
    SkillTool::Who w;
    w.label = "A plain human";
    ch::CharacterManifest worn;
    worn.race = race.empty() ? "Human" : race;
    worn.gender = female ? "Female" : "Male";
    ch::DressLook look;
    look.set("Coat", {kPlainCoat, {}});
    look.set("Leggings", {kPlainLeggings, {}});
    w.caster.manifest = armor::dress(worn, look, skin_source()).manifest;
    w.caster.manifest.look.clear();
    w.caster.manifest.look_slots.clear();
    return w;
}

namespace {

SkillTool::Who creature(uint32_t id) {
    SkillTool::Who w;
    w.label = content_name_copy(kCreatureType, id).value_or(std::string());
    if (w.label.empty()) w.label = "Creature " + std::to_string(id);
    // The NPC catalogue knows its race and clothes, when it was made before.
    const std::filesystem::path file = std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_catalogue.json");
    w.caster.creature = [id, file, files = cmap::resolve_all(kCreatureType, id)](Gw2Dat& dat, uint32_t& rig) -> std::shared_ptr<ModelPreview> {
        npc::NpcRecord record;
        record.id = id;
        if (const auto all = npc::load(file, cmap::revision()))
            if (const npc::NpcRecord* r = all->find(id)) record = *r;
        const auto read = castlemist::extract::anim_file_reader(dat);
        for (size_t i = 0; !record.model && record.race.empty() && i < files.size(); ++i)
            if (castlemist::core::is_packfile(read(files[i]), "MODL")) record.model = files[i];
        const auto* body = record.model ? nullptr : castlemist::extract::character_body(record.race, "male");   // a race has one size
        rig = body ? body->model : record.model;
        return npc::npc_model(dat, record).model;
    };
    return w;
}

} // namespace

SkillTool::Host SkillTool::app_host() {
    static const auto kept = std::make_shared<Kept>();
    Host h;
    h.kept = kept;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.source = [] { return content_tree_dat_source(); };
    h.timing = []() -> std::function<skills::Times()> {
        if (!g_app || !g_app->dat_loaded) return {};
        auto& dat = g_app->data_gw2;
        const auto base = get_by_base_id(dat, extract::kSequencesFile);
        if (!base || base > dat.mft_data_list.size()) return {};
        return [path = dat.file_info.file_path, entry = dat.mft_data_list[base - 1]] {
            const auto tpl = tpl::get_or_auto_load();
            if (!tpl) return skills::Times{};
            return extract::skill_times(cntc::decompress_cntc(read_entry_bytes(path, entry), entry.compression_flag != 0), *tpl);
        };
    };
    h.prepare = [](HWND notify) { ensure_content_map(notify); };
    h.map_ready = [] { return !content_map_building() && content_map_current(); };
    h.hold_map = []() -> std::shared_ptr<void> { return std::make_shared<MapReader>(); };
    // The end of a download of all names counts too: the names came one by one, unseen.
    h.names_epoch = [was = false, ended = uint64_t(0)]() mutable {
        const bool now = names_download_active();
        ended += was && !now;
        was = now;
        return ui::names_epoch() << 16 | ended;
    };
    h.name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); };
    h.professions = [](uint32_t skill) -> uint16_t {
        const uint16_t mask = cmap::professions()->of(kSkillType, skill);
        uint16_t out = 0;
        for (int p = 1; mask && p <= 9; ++p)
            for (size_t i = 0; i < cmap::kProfessions.size(); ++i)
                if (mask >> i & 1 && cmap::kProfessions[i] == skill_profession(p)) out |= static_cast<uint16_t>(1u << (p - 1));
        return out;
    };
    h.files = [](uint32_t type, uint32_t id) -> std::vector<uint32_t> { return cmap::resolve_all(type, id); };
    h.read_icon = [](Gw2Dat* dat, const std::vector<uint32_t>& files, int side) { return dat ? char_editor::read_icon(*dat, files, side) : Icon{}; };
    h.build_picture = [draw = BuildTool::app_host().picture](Gw2Dat* dat, uint32_t file, int side) {
        BuildTool::Picture p = draw(dat, file, side);
        return Icon{p.w, p.h, std::move(p.px)};
    };
    // A test or picture run starts as a new user does and keeps nothing.
    if (new_version_may_ask(true, environment_names())) {
        static const wchar_t* const kSkillBar = L"SkillBar";
        h.read_bar = [] { return wide_to_utf8(read_ui_pref_string(kSkillBar)); };
        h.write_bar = [](const std::string& s) { write_ui_pref_string(kSkillBar, utf8_to_wide(s)); };
    }
    h.plain_character = [](const std::string& race) { return plain_person(race, true); };
    h.creature = creature;
    h.weapon = plain_weapon;
    h.weapon_skins = weapon_skins;
    h.weapon_of_skin = [](uint32_t skin) { return weapon_of_skin(skin_source(), skin); };
    h.weapon_type = [](uint32_t skin) {
        const auto f = cmap::skin_facts().find(skin);
        return f != cmap::skin_facts().end() && f->second.type == cmap::SkinFacts::kWeapon ? static_cast<int>(f->second.part) : -1;
    };
    h.sounds = game_sounds(h.dat_path());
    h.volume = [] { return model_sound_state().volume; };
    h.set_volume = [](int v) { set_model_sound_volume(v); };
    h.open_file = [](uint32_t file) {
        if (const uint32_t base = base_of_file_id(file)) open_entry(base - 1);
    };
    return h;
}

} // namespace castlemist::ui::shell
