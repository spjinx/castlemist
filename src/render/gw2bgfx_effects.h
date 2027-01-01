/// @file
/// @brief The particle effects of "Game 1:1": the same sim and sprites as the Direct3D 11 view
///        (detail/particle_sprites.h), drawn on the bgfx surface after the model.
///
/// The sprites use Castlemist's own particle shader with the material's texture and blend, not
/// the game's particle shaders. The effect lights, discs in the other view, are left out: they
/// are no part of the game's picture.
///
/// Particles in this view are an idea from upstream (Ridwan Hidayatullah, MIT), 5028893.

#pragma once

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include <bgfx/bgfx.h>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/native/granny_pose.hpp"
#include "detail/particle_sprites.h"

namespace castlemist::gw2bgfxview {

/// Fills every level of the mipped RGBA8 texture @p h from @p src (gw2bgfx_view.cpp).
void uploadWithMips(bgfx::TextureHandle h, const ModelTextureCPU& src);

/// The depth buffer of the solid parts, with the planes it was drawn with. No texture: hard edges.
struct SceneDepth {
    bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
    float zn = 0, zf = 0;
};

class Effects {
public:
    /// The effects of @p model; drops the last one's. False when it has none, or this device
    /// cannot draw them.
    /// @param boneCount,boneName the view's rig, as its pose is indexed (step's @p pose).
    bool set(const ModelPreview& model, size_t boneCount, const std::function<const char*(size_t)>& boneName);
    /// Only what the sprites of @p model are drawn with, for a simulation that runs elsewhere (draw_sprites). The shaders
    /// are @p from's, which outlives this.
    bool set_materials(const ModelPreview& model, Effects& from);
    void clear();      ///< the model's sim and textures
    void shutdown();   ///< clear(), and the shaders: before bgfx::shutdown
    bool any() const { return sim_ != nullptr; }   ///< the model has effects
    /// Where emitter @p emitter spawns now (model space); false without such an emitter.
    bool origin(size_t emitter, float out[3]) const {
        if (!sim_ || emitter >= sim_->input().emitters.size()) return false;
        const fx::Vec3 o = sim_->origin(emitter);
        out[0] = o.x; out[1] = o.y; out[2] = o.z;
        return true;
    }
    /// Whether another step can change the picture.
    bool moving(const castlemist::extract::PartVisibility& parts) const;
    /// @p dt seconds on. An emitter whose bone @p parts hides spawns nothing.
    /// @param pose the rig as a clip poses it now (bone to model space), null with no clip: an
    ///        emitter on a bone spawns where that bone is (fxsim::Sim::set_joint).
    /// @param came,over how the bones came there, and in which time (fxsim::Sim::step)
    void step(float dt, const castlemist::extract::PartVisibility& parts,
              const std::vector<castlemist::granny::PoseXform>* pose, fxsim::Came came = fxsim::Came::Moving, float over = 0);
    /// What blows around the model from the next step on (fxsim::Sim::set_wind). @p still: no clip moves it, so an
    /// effect that waits for that is shown all the same (fxsim::Sim::set_filled).
    void set_air(bool still);
    /// The ground has passed by that much under the model (fxsim::Sim::drift).
    void drift(float x, float y) {
        if (sim_) sim_->drift({x, y, 0.0f});
    }
    /// @param modelView,modelViewProj row-vector, as bx builds them.
    /// @return how many sprites went to @p view.
    size_t draw(bgfx::ViewId view, const float modelView[16], const float modelViewProj[16], const SceneDepth& behind);
    /// Sprites with these materials.
    size_t draw_sprites(bgfx::ViewId view, const float modelViewProj[16], const SceneDepth& behind, const render::SpriteSet& sprites);
    /// How a sprite of material @p index is coloured (build_sprites).
    render::SpriteInk ink(int index) const;
    /// Some material fades out before what is solid.
    bool soft() const;
    /// Whether draw() has something to do with the depth: a live effect whose material fades out
    /// before what is solid.
    bool reads_depth() const;

private:
    struct Material {
        bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
        uint64_t blend = 0;      ///< its state word's blend bits; 0: additive
        bool straight = false;   ///< the blend multiplies by the alpha itself
        render::SpriteInk ink;
        float soft = 0;          ///< ModelMaterialCPU::softFade
    };
    struct Programs {
        bgfx::ProgramHandle program = BGFX_INVALID_HANDLE, straight = BGFX_INVALID_HANDLE;
        bgfx::UniformHandle sampler = BGFX_INVALID_HANDLE, depthSampler = BGFX_INVALID_HANDLE, softEdge = BGFX_INVALID_HANDLE;
        bgfx::TextureHandle disc = BGFX_INVALID_HANDLE;
        bgfx::VertexLayout layout;
        bool tried = false;
    };
    bool make_programs();
    void read_material(const ModelPreview& model, uint32_t position);

    std::unique_ptr<fxsim::Sim> sim_;
    std::vector<int> bones_;   ///< per emitter: its bone in the view's rig, -1 none
    bool posed_ = false;       ///< a clip has moved the emitters off their bind-pose joints
    std::map<int, Material> materials_;
    std::shared_ptr<Programs> programs_ = std::make_shared<Programs>();
};

} // namespace castlemist::gw2bgfxview
