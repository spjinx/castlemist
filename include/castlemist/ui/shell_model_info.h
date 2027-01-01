/// @file
/// @brief What the shell's Inspect panel says of the model in the 3D view: its counts, the
///        camera's distance, its skeleton's nodes, and who else uses that skeleton.
/// @ingroup ui

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "castlemist/extract/foot_pose.h"

namespace castlemist::ui::shell {

struct Catalog;

/// The model on show, as numbers. Cheap: read every 100 ms.
struct ModelFacts {
    bool model = false;          ///< a model is on show
    bool game_view = false;      ///< "Game 1:1" draws it: what follows is not known of that view
    long long vertices = 0;      ///< what the view draws now (render::shown_numbers)
    long long triangles = 0;
    int uv_sets = 0;
    float distance = 0;          ///< camera to the point it looks at, in game units (inches)
    int bones = 0, attach = 0, helpers = 0;  ///< the skeleton's nodes; all 0 without one
    bool helpers_shown = false;
    uint32_t rig_file = 0;       ///< the file that holds its skeleton; 0 = its own, or none
    bool operator==(const ModelFacts&) const = default;
};
ModelFacts model_facts();
/// Draws the skeleton's helper nodes too, or not (the first state).
void show_skeleton_helpers(bool on);

// ---- parts ------------------------------------------------------------------

/// One part (submesh) of the model on show, as the Parts list has it.
struct ModelPart {
    int index = 0;        ///< the renderer's submesh number, which show_model_part takes
    std::wstring name;    ///< the file's name for it, else "Mesh 3"
    std::wstring mesh;    ///< "mesh 3" beside a name, "" when that is the name; "far copy" for one
    int vertices = 0;     ///< what it draws at the level of detail on show
    bool shown = false;   ///< the view on screen draws it now
    bool picked = false;  ///< the user's choice; the clip no longer shows or hides it
    bool far_copy = false;   ///< a rough copy the game shows at a distance: listed at every level, off up close
    bool operator==(const ModelPart&) const = default;
};
/// The parts of the level of detail on show, in the file's order, then the far copies. In "Game 1:1" the parts that
/// view draws. Empty with no model, or when the map is on show.
std::vector<ModelPart> model_parts();
/// "Parts: 5 of 7 shown", "Parts: 5 of 5 shown, 2 far copies" (the far copies are not parts to
/// miss); far copies alone count as parts. "" for an empty list.
std::string model_parts_title(const std::vector<ModelPart>& parts);
/// @name What the 3D views draw: both of them, never an export
/// @{
void show_model_part(int index, bool on);
void hide_model_parts();
void reset_model_parts();   ///< back to what the clip (or the model at rest) shows
/// @}

// ---- blend shapes ------------------------------------------------------------

/// One blend shape the model's file holds, over every mesh that has one of that name.
struct BlendShape {
    std::string name;          ///< as the file has it: twelve small letters at most
    size_t vertices = 0;       ///< how many it moves, all meshes together
    std::vector<int> meshes;   ///< which (the renderer's mesh numbers)
    float weight = 0;          ///< what the 3D view draws now, 1 = in full; a clip can go past 0 and 1
    bool held = false;         ///< set by hand: no clip moves it until reset_blend_shapes()
    bool operator==(const BlendShape&) const = default;
};
/// The blend shapes of the model on show, in the file's order; empty when it has none. Every
/// model starts with all of them at 0, or where its clip has them.
std::vector<BlendShape> model_blend_shapes();
/// "190 vertices \u00B7 mesh 0", "236 vertices \u00B7 3 meshes" (UTF-8).
std::string blend_shape_reach(const BlendShape& shape);
/// Whether set_blend_shape() shows. "Game 1:1" draws the file by itself and has no other's shapes.
bool blend_shapes_move();
/// @name What the 3D view draws; never an export
/// @{
void set_blend_shape(const std::string& name, float weight);
void reset_blend_shapes();
/// @}

/// How fast the model plays, its clip and its effects, in both 3D views: 1 = as made. Every new
/// model starts at 1.
float model_speed();
void set_model_speed(float speed);

/// The model turns its head, neck and spine to the camera with the game's own settings, in both
/// 3D views (render/aim_view.h). Off at first; it stays on for the next model.
struct LookAtCamera {
    bool ok = false;      ///< there is a rig the game's settings fit
    bool on = false;
    std::string note;     ///< why not, or why it does not turn right now; else ""
    bool operator==(const LookAtCamera&) const = default;
};
LookAtCamera look_at_camera();
void set_look_at_camera(bool on);

/// The toolbar's Portrait button: the view goes where the game puts its camera for a picture of the
/// model's head (render/portrait_view.h), in both 3D views.
struct ModelPortrait {
    bool shown = false;   ///< the model has portrait points, or a head to look at
    bool ok = false;      ///< and it stands alone in the view
    bool on = false;      ///< the view is there, not turned or zoomed since
    bool more = false;    ///< another press shows another side
    bool operator==(const ModelPortrait&) const = default;
};
ModelPortrait portrait_state();
/// To the portrait, or from there to its other side. A model at rest takes the pose the game uses.
void next_portrait();

/// The model stands on a ground that slopes, in both 3D views (render/ground_view.h), when the game puts
/// its feet on the ground. Off at first; it stays for the next model.
struct GroundUnder {
    bool ok = false;      ///< the game does so with this model
    std::string note;     ///< why not; else ""
    castlemist::extract::SlopedGround ground;
    bool operator==(const GroundUnder&) const = default;
};
GroundUnder ground_under();
void set_ground_under(const castlemist::extract::SlopedGround& ground);

/// Ears, tails, capes and coat flaps swing (render/spring_view.h), in the model's two 3D views and on maps.
/// On at first; remembered.
struct SwingingParts {
    bool ok = false;      ///< the model has some
    bool on = true;
    bool operator==(const SwingingParts&) const = default;
};
SwingingParts swinging_parts();
void set_swinging_parts(bool on);
void restore_swinging_parts();   ///< as it was left; once, at the start

/// A plant sways in a light wind (render/plant_view.h), in the 3D views of one model. On at first; remembered.
struct PlantWind {
    bool ok = false;      ///< the model has a part that sways
    bool on = true;
    bool operator==(const PlantWind&) const = default;
};
PlantWind plant_wind();
void set_plant_wind(bool on);
void restore_plant_wind();       ///< as it was left; once, at the start

/// "3.42 m  (134.6 units)": one game unit is one inch. "" for 0.
std::string distance_label(float units);
/// "119 bones", "1 attach point", ...
std::string node_count_label(int n, const char* one, const char* many);

/// The other entries on the skeleton of the entry on show, from the open catalogue: nothing
/// is read from the archive.
struct RigShare {
    bool known = false;           ///< the catalogue has the models' skeleton links
    uint32_t rig_base = 0;        ///< the file that holds the skeleton, when it is another entry
    std::vector<uint32_t> bases;  ///< who else names it (models_of_rig)
};
/// @param rig_file ModelFacts::rig_file; 0: @p base holds the skeleton itself.
RigShare rig_share(const Catalog& c, uint32_t base, uint32_t rig_file);

} // namespace castlemist::ui::shell
