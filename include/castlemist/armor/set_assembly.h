#ifndef CASTLEMIST_ARMOR_SET_ASSEMBLY_H
#define CASTLEMIST_ARMOR_SET_ASSEMBLY_H

// An armor set dressed on a race body: a set, a race and gender, a body type and dyes become
// the CharacterManifest and AssemblyOptions the Character Ripper's assembler already takes
// (ripper/assemble.h: assemble_character_model for a preview, assemble_character_separate
// for a file per piece; ripper/vrchat.h export_vrchat). For one .glb use export_set_glb
// below: it is assemble_character plus names for the body meshes under the armor.
// Only export_set_glb opens the dat; nothing here opens a window. npc::npc_assembly dresses
// NPC looks the same way.
//
// Threads: set_assembly reads the content map (dye colours, a look's colours, the skins'
// files), so call it on the UI thread, or under the content map's reader guard. A worker
// that assembles or exports (ripper::assemble_character_model, export_set_glb, ...) must
// hold that guard (ui/content_map_service.h acquire_content_map_reader /
// release_content_map_reader) until it is done, as the Character Ripper's workers do: the
// assembler reads the content map too, and a rebuild must wait for it.

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/armor/sets.h"
#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest.h"
#include "castlemist/format/composite.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"

namespace castlemist::armor {

/// SetDye::material: the material each piece's own channel is made of (the Composite's
/// dye flags for the race's piece). One fixed material cannot suit every piece of a set.
constexpr int kDyeMaterialAuto = -1;

/// SetDye::color_id: this channel keeps each piece's own default dye.
constexpr uint32_t kDyeOwn = 0;

/// One dye channel for the whole set.
struct SetDye {
    uint32_t color_id = ripper::kDyeRemover;
    int material = kDyeMaterialAuto;  ///< index into ripper::kDyeMaterials, or kDyeMaterialAuto
};

struct SetRequest {
    std::string race = "Human";   ///< "Asura", "Charr", "Human", "Norn", "Sylvari" (any case)
    std::string gender = "Male";  ///< "Male" or "Female" (any case)
    /// Body type: index into the race's physiques (ripper::physique_count); -1 = the look's
    /// own, or the models as they come.
    int physique = -1;
    /// One dye per channel for the whole set; none = each piece in its own default dyes.
    /// Either way a channel's shift is taken for the material that channel has on the piece.
    std::optional<std::array<SetDye, 4>> dyes;
    /// One of the set's names (ArmorSet::variants, any case): every slot wears that name's
    /// skin, in its default dyes ("Sheepskin" of the shared cultural set "cultlab"). Empty:
    /// the variant made for the race when the skins say so, else the set's first name.
    /// A slot whose piece is marked for other races only takes the slot's piece marked for
    /// this race, with or without game names.
    std::string variant;
    /// Slot -> the skin to wear there, when it is not the slot's first piece (an alternate).
    /// Wins over `variant` for that slot.
    std::map<uint8_t, uint32_t> choices;
    /// The body under the armor: a saved look, or none for the race's first face and hair.
    std::optional<character::CharacterLook> look;
    /// Also carry the aquatic helm. The assembler never puts it on the land character: it
    /// writes it as a piece of its own in per-piece exports.
    bool aquatic = false;
};

/// The body and undergarments under the armor are never left out: the
/// options are the preview's (ripper::AssemblyOptions::keep_covered_body), so those meshes stay
/// in the model on their own UV1 tile, marked uvDiscarded. export_set_glb writes the whole body
/// as the Character Ripper's one-file export does: bare under the armor, and a bare face.
struct SetAssembly {
    character::CharacterManifest manifest;
    ripper::AssemblyOptions options;
    std::string variant;  ///< the name the pieces were taken from; "" for a set with one name
    /// Pieces left off, each a short sentence: "Coat: not made for Charr Female",
    /// "Helm: no model".
    std::vector<std::string> missing;
};

/// "human" -> "Human", "FEMALE" -> "Female"; "" when it is not a playable race / a gender.
std::string race_name(const std::string& race);
std::string gender_name(const std::string& gender);

/// The manifest and options for `set` on `request`'s race. With `comp` (the Composite), a
/// piece the race has no model for is left off and named in `missing`; without it every
/// piece with a token is kept and the assembler reports what it could not dress.
/// Dye shifts and the look's colours come from the loaded content map; without one the
/// pieces are undyed (Dye Remover) and the look's colours stay as authored.
SetAssembly set_assembly(const ArmorSet& set, const SetRequest& request, const composite::Composite* comp = nullptr);

/// One .glb of the dressed set, as ripper::assemble_character writes it, with each body mesh
/// under the armor as a node of its own: named "Body_Chest", "Body_Legs", "Body_Hands",
/// "Body_Feet", "Undergarment_Top" or "Undergarment_Bottom" (hair under a helm: "Hair"), with the extras
/// "castlemist_part", "castlemist_covered_by" (the slot over it) and "castlemist_uv_tile"
/// (its UV1 tile). A viewer without UV discard draws those meshes, so skin can show through
/// the armor: `covered` (when given) gets their node names for a note to the user.
ripper::AssemblyReport export_set_glb(const SetAssembly& assembly, const std::string& dat_path,
                                      const std::string& glb_path, std::vector<std::string>* covered = nullptr);
/// The naming step of export_set_glb on a built model (ripper::assemble_character_model):
/// returns the names it gave, in mesh order, each once.
std::vector<std::string> name_covered_body(ModelPreview& model);

/// The dyes a piece gets when the request names none: its default dye colours, Dye Remover
/// where it has none, each on the channel's material from `dye_flags` (piece_dye_flags();
/// two bits a channel: 0 cloth, 1 leather, 2 metal, 3 fur).
std::array<ripper::DyeChoice, 4> default_dye_choices(const Piece& piece, uint32_t dye_flags = 0);
/// The material of dye channel 0..3 in a piece's dye flags: an index into ripper::kDyeMaterials.
constexpr int dye_material(uint32_t dye_flags, size_t channel) { return static_cast<int>((dye_flags >> (2 * channel)) & 3u); }
/// The Composite's dye flags of the piece a race wears for a token; 0 (cloth) when the race
/// has no such piece.
uint32_t piece_dye_flags(const composite::Composite& comp, const std::string& race_and_gender, uint64_t token);

/// The dye channels the race's piece has a mask for: bit 0..3; 0 when it has no such piece.
uint8_t piece_dye_channels(const composite::Composite& comp, const std::string& race_and_gender, uint64_t token);

/// The model a race wears for a piece (the Composite's mesh for the token; what a set page
/// opens when a piece is clicked), 0 when the race has none.
uint32_t piece_model(const composite::Composite& comp, const std::string& race_and_gender, uint64_t token);

/// A saved look for the body: the first of `characters` (names, in order) that `store` has a
/// look for. A look does not record its race, so the caller names the characters of the
/// wanted race. None = use the default face and hair.
std::optional<character::CharacterLook> saved_look(const character::LookStore& store,
                                                   const std::vector<std::string>& characters);

} // namespace castlemist::armor

#endif // CASTLEMIST_ARMOR_SET_ASSEMBLY_H
