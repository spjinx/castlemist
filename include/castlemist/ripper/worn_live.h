/// @file
/// @brief Reads what of the armor a character wears lives (castlemist/extract/worn_live.h): the bones that move by
///        themselves with their clips, the effect models, the glow.
/// @ingroup ripper

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/extract/worn_live.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/shader_dye.h"

struct ModelJoint;
struct ModelPreview;

namespace castlemist::ripper {

/// The armor effects of a piece: of its skin, or of its composite entry's token where the skin is not known.
const std::vector<cmap::ArmorEffect>& piece_effects(uint32_t skin_id, uint64_t token);

/// The race's file for the animation role @p role, 0 = none. @p shared: the race it borrows pieces from, or null.
uint32_t role_file(const composite::CompositeRace& race, const composite::CompositeRace* shared, uint64_t role);

/// The bones of @p piece (names, as in its file) that @p body has not.
std::vector<std::string> own_bones(const std::vector<std::string>& piece, const std::vector<std::string>& body);

class WornReader {
public:
    /// @p game_materials: the effect models keep the game's shaders (ModelPreview::gameMaterials).
    WornReader(Gw2Dat& dat, bool game_materials) : dat_(dat), game_materials_(game_materials) {}

    /// The clips of a role's file, for the bones @p bones alone. Without one that moves any of them: no clips.
    extract::WornMotion motion(const std::string& piece, uint64_t role, uint32_t file, std::vector<std::string> bones);
    /// The effect models and the glow of a piece, on a body with the bones @p body.
    /// @param dyes  the piece's (manifest_dye_uniforms()): some effects take them
    void effects(const std::string& piece, const std::vector<cmap::ArmorEffect>& effects, const std::vector<std::string>& body,
                 const ShaderUniforms& dyes, extract::WornLive& out);
    /// All that lives of one piece worn by itself, its own rig as its file has it (render/gw2bgfx_view.h draws a character
    /// so). Null when nothing does.
    /// @param body  the bones of the race's rig
    std::shared_ptr<const extract::WornLive> piece(const std::string& slot, const composite::CompositeRace& race,
                                                   const composite::CompositeRace* shared, const composite::CompositeFileData& entry,
                                                   uint32_t skin_id, const std::vector<std::string>& body, const ShaderUniforms& dyes);
    /// The models in @p effects that @p race_key ("CharrFemale") shows, on a body with the bones @p body.
    void shown(const std::string& piece, extract::WornEffect::By by, const std::vector<cmap::ShownEffect>& effects, const std::string& race_key,
               const std::vector<std::string>& body, extract::WornLive& out);
    /// The sounds in @p sounds that go with an emote of @p race_key.
    std::vector<extract::WornSound> sounds(const std::vector<cmap::ShownSound>& sounds, const std::string& race_key);
    /// What a weapon in the slot @p piece shows and leaves at each step. One that is put away shows nothing of a fight.
    void weapon(const std::string& piece, uint32_t skin_id, bool off_hand, bool in_hand, const std::string& race_key,
                const std::vector<std::string>& body, extract::WornLive& out);
    /// Keeps only what @p live still uses of the models read.
    void keep_only(const extract::WornLive& live);

private:
    struct Role {
        std::vector<castlemist::granny::Anim> clips;
        std::vector<uint64_t> tokens;
    };
    const Role& role(uint32_t file);
    std::shared_ptr<const ModelPreview> model(uint32_t file);

    Gw2Dat& dat_;
    bool game_materials_ = false;
    std::map<uint32_t, Role> roles_;
    std::map<uint32_t, std::shared_ptr<const ModelPreview>> models_;
    std::map<std::pair<uint32_t, uint64_t>, std::shared_ptr<const ModelPreview>> dyed_;   ///< by file and dyes
};

/// What a character of the race @p race_key shows with an emote and at its steps, read from @p dat when it is asked for.
/// @param body  the bones of the race's rig
std::shared_ptr<const extract::WornMore> worn_more(std::shared_ptr<Gw2Dat> dat, const std::string& race_key, std::vector<std::string> body,
                                                   bool game_materials);

/// @brief The footprint @p file as one more material of @p to: a picture of how the ground is pressed, as a normal map; here
///        it is light and shadow to lay over whatever ground there is. @return the material, -1: it can not be read.
int add_print_picture(Gw2Dat& dat, uint32_t file, ModelPreview& to);

/// Some material of an effect takes the dyes of what it hangs on: it has a dye mask.
bool takes_dyes(const ModelPreview& effect);

/// @brief @p effect in @p dyes. The game's shaders dye a sprite's colour channel by channel through the mask; here the
///        particles' colours are, with the mask's mean. A material that names its own two colours (`startcl`, `endcl`)
///        has these for its particles: theirs only say how far between the two they are.
ModelPreview dyed_effect(const ModelPreview& effect, const ShaderUniforms& dyes);

/// Tells dyes apart, never 0.
uint64_t dyes_key(const ShaderUniforms& dyes);

/// @brief After @p from, a piece's own rig, was merged into @p to: a bone of its own can hang on a body bone that
///        stands elsewhere there. Its tracks then start from there too. Returns how many bones that were.
size_t fit_motion(extract::WornMotion& motion, const std::vector<ModelJoint>& from, const std::vector<ModelJoint>& to);

/// @brief Puts the motions' clips among @p model's, so that what changes its rest pose changes them too
///        (clip_rebase.h), and takes them out again.
class ClipsAlong {
public:
    ClipsAlong(ModelPreview& model, extract::WornLive* live);
    ~ClipsAlong();
    ClipsAlong(const ClipsAlong&) = delete;
    ClipsAlong& operator=(const ClipsAlong&) = delete;

private:
    ModelPreview& model_;
    extract::WornLive* live_;
    size_t first_ = 0;
};

/// "glow" as the shaders take it, from an effect's colour (ARGB).
std::array<float, 4> glow_value(uint32_t argb);

}  // namespace castlemist::ripper
