#include "castlemist/armor/set_assembly.h"

#include <algorithm>
#include <cctype>

#include "castlemist/format/content_map.h"
#include "castlemist/ripper/look.h"

namespace castlemist::armor {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string one_of(const std::string& value, std::initializer_list<const char*> names) {
    const std::string want = lower(value);
    for (const char* n : names)
        if (lower(n) == want) return n;
    return {};
}

const composite::CompositeRace* find_race(const composite::Composite& comp, const std::string& name) {
    const std::string want = lower(name);
    if (want.empty()) return nullptr;
    for (const composite::CompositeRace& r : comp.races)
        if (lower(r.name) == want) return &r;
    for (const composite::CompositeRace& r : comp.races)  // tokens are cut at 12 letters
        if (lower(r.name).starts_with(want)) return &r;
    return nullptr;
}

}  // namespace

std::string race_name(const std::string& race) { return one_of(race, {"Asura", "Charr", "Human", "Norn", "Sylvari"}); }
std::string gender_name(const std::string& gender) { return one_of(gender, {"Male", "Female"}); }

std::array<ripper::DyeChoice, 4> default_dye_choices(const Piece& piece, uint32_t dye_flags) {
    std::array<ripper::DyeChoice, 4> out{};
    for (size_t c = 0; c < 4; ++c)
        out[c] = {piece.default_dyes[c] ? piece.default_dyes[c] : ripper::kDyeRemover, dye_material(dye_flags, c)};
    return out;
}

namespace {

const composite::CompositeFileData* piece_data(const composite::Composite& comp, const std::string& race_and_gender,
                                               uint64_t token) {
    const composite::CompositeRace* race = find_race(comp, race_and_gender);
    if (!race || !token) return nullptr;
    if (auto it = race->file_data.find(token); it != race->file_data.end()) return &it->second;
    if (race->variant_ref_race)
        if (const composite::CompositeRace* ref = find_race(comp, token_code(race->variant_ref_race)))
            if (auto it = ref->file_data.find(token); ref != race && it != ref->file_data.end()) return &it->second;
    return nullptr;
}

}  // namespace

uint32_t piece_dye_flags(const composite::Composite& comp, const std::string& race_and_gender, uint64_t token) {
    const composite::CompositeFileData* fd = piece_data(comp, race_and_gender, token);
    return fd ? fd->dye_flags : 0;
}

uint8_t piece_dye_channels(const composite::Composite& comp, const std::string& race_and_gender, uint64_t token) {
    const composite::CompositeFileData* fd = piece_data(comp, race_and_gender, token);
    uint8_t bits = 0;
    for (size_t c = 0; fd && c < 4; ++c)
        if (fd->offers_dye(c)) bits |= static_cast<uint8_t>(1u << c);
    return bits;
}

uint32_t piece_model(const composite::Composite& comp, const std::string& race_and_gender, uint64_t token) {
    const composite::CompositeFileData* fd = piece_data(comp, race_and_gender, token);
    return fd ? fd->mesh_base : 0;
}

std::optional<character::CharacterLook> saved_look(const character::LookStore& store,
                                                   const std::vector<std::string>& characters) {
    for (const std::string& name : characters)
        if (std::optional<character::CharacterLook> look = store.get(name)) return look;
    return std::nullopt;
}

SetAssembly set_assembly(const ArmorSet& set, const SetRequest& request, const composite::Composite* comp) {
    SetAssembly out;
    character::CharacterManifest& m = out.manifest;
    m.race = race_name(request.race).empty() ? request.race : race_name(request.race);
    m.gender = gender_name(request.gender).empty() ? request.gender : gender_name(request.gender);
    const std::string race = m.race + m.gender;
    const uint8_t race_bits = race_bit(m.race);
    // The name to dress in: the one asked for, else the one made for this race.
    const Variant* variant = request.variant.empty() ? set.variant_for_race(m.race) : set.variant(request.variant);
    if (!request.variant.empty() && !variant)
        out.missing.push_back("\"" + request.variant + "\" is not one of this set's names");
    if (variant) out.variant = variant->name;
    m.name = (variant ? variant->name : set.label()) + " (" + weight_name(set.weight) + ")";

    for (size_t si = 0; si < set.slots.size(); ++si) {
        const SetSlot& slot = set.slots[si];
        if (slot.slot == HelmAquatic && !request.aquatic) continue;
        const Piece* piece = &slot.primary;
        if (variant && si < variant->skins.size() && variant->skins[si])
            for (const Piece& alt : slot.alternates)
                if (alt.skin_id == variant->skins[si]) piece = &alt;
        // A piece marked for other races only: the slot's piece marked for this race, when
        // it has one (a name that does not reach this slot, or no game names at all).
        const bool named = variant && si < variant->skins.size() && variant->skins[si];
        if (!named && race_bits && piece->races && !(piece->races & race_bits)) {
            const Piece* own = (slot.primary.races & race_bits) ? &slot.primary : nullptr;
            for (const Piece& alt : slot.alternates)
                if (!own && (alt.races & race_bits)) own = &alt;
            if (own) piece = own;
        }
        if (auto choice = request.choices.find(slot.slot); choice != request.choices.end()) {
            if (slot.primary.skin_id == choice->second) piece = &slot.primary;
            for (const Piece& alt : slot.alternates)
                if (alt.skin_id == choice->second) piece = &alt;
            if (piece->skin_id != choice->second)
                out.missing.push_back(std::string(slot_name(slot.slot)) + ": skin " + std::to_string(choice->second) +
                                      " is not one of this set's pieces");
        }
        if (!piece->token) {
            out.missing.push_back(std::string(slot_name(slot.slot)) + ": no model");
            continue;
        }
        if (comp && !race_has_piece(*comp, race, piece->token)) {
            out.missing.push_back(std::string(slot_name(slot.slot)) + ": not made for " + m.race + " " + m.gender);
            continue;
        }
        character::ManifestPiece p;
        p.slot = slot_name(slot.slot);
        p.skin_id = piece->skin_id;
        p.skin_name = piece->name.empty() ? piece->code : piece->name;
        p.weight_class = weight_name(set.weight);
        p.skin_type = "Armor";  // assemble_character only dresses pieces typed Armor
        p.skin_token = piece->token;
        p.file_ids = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, piece->skin_id);
        // Each channel's dye on the material that channel is on this race's piece.
        const uint32_t dye_flags = comp ? piece_dye_flags(*comp, race, piece->token) : 0;
        std::array<ripper::DyeChoice, 4> dyes = default_dye_choices(*piece, dye_flags);
        if (request.dyes)
            for (size_t c = 0; c < 4; ++c) {
                const SetDye& d = (*request.dyes)[c];
                if (d.color_id == kDyeOwn) continue;  // the piece's own dye, set above
                dyes[c] = {d.color_id, d.material == kDyeMaterialAuto ? dye_material(dye_flags, c) : d.material};
            }
        p.dyes = ripper::preview_dyes(dyes);
        p.status = character::PieceStatus::Ok;
        m.pieces.push_back(std::move(p));
    }

    ripper::AssemblyOptions& opt = out.options;
    opt.weapons = ripper::WeaponPlacement::None;
    opt.aquatic = request.aquatic;
    opt.hide_covered_body = opt.keep_covered_body = true;  // on show; never dropped: see SetAssembly
    if (request.look) ripper::apply_look(opt, *request.look, m.race, m.gender);
    if (request.physique >= 0) opt.physique = request.physique, opt.skin_style = -1;
    return out;
}

std::vector<std::string> name_covered_body(ModelPreview& model) {
    static const std::pair<const char*, const char*> kNames[] = {
        {"body chest", "Body_Chest"}, {"body legs", "Body_Legs"},   {"body hands", "Body_Hands"},
        {"body feet", "Body_Feet"},   {"undergarment top", "Undergarment_Top"},
        {"undergarment bottom", "Undergarment_Bottom"}};
    std::vector<std::string> out;
    for (ModelMeshCPU& mesh : model.meshes) {
        if (!mesh.partNote || mesh.partNote->coveredBy.empty()) continue;
        for (const auto& [part, name] : kNames)
            if (mesh.partNote->part == part) mesh.meshName = name;
        if (std::find(out.begin(), out.end(), mesh.meshName) == out.end()) out.push_back(mesh.meshName);
    }
    return out;
}

ripper::AssemblyReport export_set_glb(const SetAssembly& assembly, const std::string& dat_path,
                                      const std::string& glb_path, std::vector<std::string>* covered) {
    ripper::AssemblyOptions options = assembly.options;
    // The file: the whole body as meshes of its own, bare under the armor and in the face.
    options.hide_covered_body = options.keep_covered_body = false;
    ModelPreview model;
    ripper::AssemblyReport rep = ripper::assemble_character_model(assembly.manifest, dat_path, model, options);
    if (!rep.ok) return rep;
    rep.ok = false;
    std::vector<std::string> names = name_covered_body(model);
    if (covered) *covered = std::move(names);
    // The clip warning is already in the report (assemble_character_model).
    ripper::finish_combined_character(std::move(model), glb_path, options, {}, rep);
    return rep;
}

}  // namespace castlemist::armor
