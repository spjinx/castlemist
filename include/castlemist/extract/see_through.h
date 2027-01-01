/// @file
/// @brief See-through materials (veils, gauze, ghosts, holograms, flames, glass): their surface as
///        one picture with a real opacity, so that the Full look and every export agree.
///
/// Nothing is guessed from a texture. The game's own state says whether a material blends, and its
/// own two shaders are run on the CPU (src/extract/dxbc_run.h) for each texel of the picture, in a
/// plain white light, so whatever feeds the opacity there does here: a texture's alpha, a mask, a
/// constant, the vertex colour, the angle it is seen from, the scene behind. A material the game
/// does not blend, whose shader does not draw the scene behind it, is never touched.
/// @ingroup extract

#pragma once

#include "castlemist/extract/model_types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace castlemist::extract {

/// True when the game draws what is behind @p g through it: its state blends, by an equation a
/// picture with an alpha can say, or its shader draws the scene (samples_scene).
bool is_see_through(const GameMaterial& g);

/// Asked now and then while a surface is made (from its worker threads too): true gives it up.
using StopFn = std::function<bool()>;

/// Surfaces made before, for a model that is built again and again with small changes (the character
/// editor). One is used again when its shaders, its meshes and every part of the atlas it read are the
/// same, whatever else in the atlas changed. Not for two threads at once.
class SurfaceCache {
public:
    SurfaceCache();
    ~SurfaceCache();
    void next_build();
    void drop_unused();   ///< what the last two builds did not use
    size_t hits() const;   ///< how many were used again, ever

    struct Impl;
    Impl& impl() { return *impl_; }

private:
    std::unique_ptr<Impl> impl_;
};

/// Bakes ModelMaterialCPU::surfaceTex of material @p at (seeThrough must be set). @p atlasDiffuse /
/// @p atlasNormal: what the runtime atlas's slots read (not one of model.textures, which grows), null
/// when there is none; a material that reads the atlas is left alone then.
///
/// Left without one, and drawn and exported as before: a shader the CPU cannot run, constants a
/// clip animates, and a surface that turns out to be all solid with holes (hair, foliage: cut-out
/// stays cut-out).
/// @return true when the material has a surface.
bool bake_surface(ModelPreview& model, size_t at, const ModelTextureCPU* atlasDiffuse = nullptr,
                  const ModelTextureCPU* atlasNormal = nullptr, const StopFn& stop = {}, SurfaceCache* cache = nullptr);

/// bake_surface() of every see-through material a mesh draws. Again after the atlas changed: the
/// pictures that read it are replaced, not added to; the others stay.
void bake_surfaces(ModelPreview& model, const ModelTextureCPU* atlasDiffuse = nullptr, const ModelTextureCPU* atlasNormal = nullptr,
                   const StopFn& stop = {});

/// What a solid material's own shaders draw, as two pictures on the UV set @p uv: in the white
/// light a character stands in, and in the dark (what glows by itself). For a material that is no picture
/// times light (an infusion's stars, stone or fire).
struct LitSurface {
    ModelTextureCPU lit, dark;         ///< alpha 0: the shader cuts it away, or no mesh is there
    std::vector<uint8_t> covered;      ///< by texel: a mesh of the material shows it
    bool turns = false;                ///< what glows is not the same from every side: the pictures hold the mean
};
/// The mean of what is seen from a few sides, at one moment. @p model: the material's meshes (every one of them
/// is drawn) and the textures @p g names. @p side: of the pictures. @p dark: false leaves
/// LitSurface::dark and turns out, in half the time. False as bake_surface().
bool bake_lit(const ModelPreview& model, const GameMaterial& g, uint8_t uv, int side, const ModelTextureCPU* atlasDiffuse,
              const ModelTextureCPU* atlasNormal, const StopFn& stop, LitSurface& out, bool dark = true);

/// The materials bake_surfaces() would bake.
std::vector<uint32_t> surfaces_to_bake(const ModelPreview& model);

/// One made apart from the model it is for (a window shows the model meanwhile).
struct Surface {
    uint32_t material = 0;
    bool ok = false;   ///< false: this material has none
    ModelTextureCPU tex;
    uint8_t uv = 0;
};
/// The surfaces of the materials @p which. Only reads: the meshes and the files' textures of @p model,
/// and @p materials, which stand in for the model's own (another colour, another dye). None when stopped.
std::vector<Surface> make_surfaces(const ModelPreview& model, const std::vector<ModelMaterialCPU>& materials,
                                   const std::vector<uint32_t>& which, const ModelTextureCPU* atlasDiffuse,
                                   const ModelTextureCPU* atlasNormal, const StopFn& stop = {});
/// Whether time or a clip changes the surface of @p mat: its constants, or how its textures lie.
bool surface_moves(const ModelPreview& model, const ModelMaterialCPU& mat);
/// The surface of material @p at @p seconds into clip @p clip (-1: at rest), also where a clip animates
/// its constants. Not ok as with bake_surface(), and for a material that reads the runtime atlas.
Surface surface_at(const ModelPreview& model, size_t at, int clip, float seconds, const StopFn& stop = {});
/// Gives a material its surface: in place of the one it has, or as a new texture.
void put_surface(ModelPreview& model, Surface&& s);

}  // namespace castlemist::extract
