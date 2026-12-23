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

namespace castlemist::gw2bgfxview {

/// Fills every level of the mipped RGBA8 texture @p h from @p src (gw2bgfx_view.cpp).
void uploadWithMips(bgfx::TextureHandle h, const ModelTextureCPU& src);

class Effects {
public:
    /// The effects of @p model; drops the last one's. False when it has none, or this device
    /// cannot draw them.
    /// @param boneCount,boneName the view's rig, as its pose is indexed (step's @p pose).
    bool set(const ModelPreview& model, size_t boneCount, const std::function<const char*(size_t)>& boneName);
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
    void step(float dt, const castlemist::extract::PartVisibility& parts,
              const std::vector<castlemist::granny::PoseXform>* pose);
    /// @param modelView,modelViewProj row-vector, as bx builds them.
    /// @return how many sprites went to @p view.
    size_t draw(bgfx::ViewId view, const float modelView[16], const float modelViewProj[16]);

private:
    struct Material {
        bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
        uint64_t blend = 0;      ///< its state word's blend bits; 0: additive
        bool straight = false;   ///< the blend multiplies by the alpha itself
        float gain = 1.0f;       ///< x colour; -1: a screen distortion, not drawn
    };
    bool make_programs();

    std::unique_ptr<fxsim::Sim> sim_;
    std::vector<int> bones_;   ///< per emitter: its bone in the view's rig, -1 none
    bool posed_ = false;       ///< a clip has moved the emitters off their bind-pose joints
    std::map<int, Material> materials_;
    bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE, straight_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle sampler_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle disc_ = BGFX_INVALID_HANDLE;
    bgfx::VertexLayout layout_;
    bool tried_ = false;
};

} // namespace castlemist::gw2bgfxview
