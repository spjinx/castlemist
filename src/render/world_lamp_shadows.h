/// @file
/// @brief The shadows of the best spot lamps near the camera (docs/research/gw2-map-lighting.md, "Shadows of spot lamps"):
///        a depth picture for each, drawn as the lamp sees it, which the lamps' own shader reads (world_lights_hlsl.h).
///
/// Which lamps have one is WorldLights' choice. Each frame: begin() with its shades(), add() what casts, draw(). A picture
/// is drawn again only when something in it changed. While plants and props move by themselves the lamps take turns, one a
/// frame, to be looked at.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>

#include "detail/math.h"
#include "world_lights.h"
#include "world_live_shadows.h"
#include "world_shadow_casters.h"

namespace castlemist::render {

inline constexpr int kLampShadowSize = 512;          ///< points a side of each picture
inline constexpr float kLampShadowSlack = 1.003f;    ///< a place counts as this much nearer to the lamp than it is
inline constexpr UINT kLampShadowTexture = 20;       ///< t20 of the pixel shader, one layer a lamp
inline constexpr UINT kLampShadowSampler = 11;

/// @brief Where the picture of a lamp that reaches @p farDistance begins. What is nearer, the lamp's own body as a rule,
///        casts no shadow. The shader works it out in the same way.
float lamp_shadow_near(float farDistance);
/// @brief What spot @p l sees, row-vector: its light fills the picture, as that of its own picture does.
Mat4 lamp_shadow_view(const ShownLight& l);

class WorldLampShadows {
public:
    /// Forgets the pictures and the device's objects.
    void reset() { *this = WorldLampShadows{}; }
    /// Makes what it needs. False when the device refuses.
    bool create(ID3D11Device* dev);

    /// @brief Starts a frame for the lamps @p shades (WorldLights::shades). After create().
    /// @param more  another frame is sure to follow, so a lamp may wait for its turn
    void begin(ID3D11DeviceContext* ctx, const LampShade (&shades)[kShadowLamps], bool more = false);
    bool wanted() const { return wanted_; }          ///< a lamp has a shadow: add() what casts, then draw()
    bool draws(int k) const { return wanted_ && now_[k].asks; }   ///< lamp @p k is looked at in this frame
    int lamps() const;                               ///< how many have a shadow
    /// The six planes around what lamp @p k lights.
    void planes(int k, float out[6][4]) const;
    /// Whether a ball is in the light of lamp @p k and at least a point of its picture wide.
    bool reaches(int k, const float at[3], float radius) const;
    /// Two lamps can be added to at once, on two threads.
    void add(int k, const ShadowCaster& c);
    void add(int k, const ShadowGround& g);
    /// @brief Draws the pictures in which something changed and binds them all. The caller sets its targets and states
    ///        again. @return the draw calls.
    int draw(ID3D11DeviceContext* ctx, ShadowCasterPass& pass, const TextureCache& textures, const PlantCB* wind);
    bool shown() const { return shown_; }            ///< they are bound
    int drawn() const { return drawn_; }             ///< pictures the last draw() drew
    size_t size() const;                             ///< what was added since begin()
    /// Binds the sampler again: the game's own materials take every slot.
    void bind_sampler(ID3D11DeviceContext* ctx) const {
        if (shown_) ctx->PSSetSamplers(kLampShadowSampler, 1, sampler_.GetAddressOf());
    }
    void unbind(ID3D11DeviceContext* ctx);

private:
    struct Lamp {
        bool on = false, asks = false;
        ShownLight light;
        Mat4 view{};
        float planes[6][4] = {};
        float point = 0;             ///< how wide a point of the picture is at distance 1
        uint64_t viewed = 0;         ///< the view its picture was looked at with
        uint64_t seen = 0;           ///< a sum over what was added: the order does not count
        uint64_t has = 0;            ///< and over what is in its picture; 0: nothing is
        size_t added = 0;            ///< since begin()
        ShadowCasterList list;
    };
    ID3D11Device* made_ = nullptr;
    bool ok_ = false, wanted_ = false, shown_ = false;
    int drawn_ = 0, turn_ = 0;
    Lamp now_[kShadowLamps];
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv_[kShadowLamps];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
};

/// @brief All shadow pictures of a frame, for who gathers what casts: the sun's first, then the lamps'.
class ShadowPictures {
public:
    ShadowPictures(WorldLiveShadows& sun, WorldLampShadows* lamps = nullptr) : sun_(sun), lamps_(lamps) {}
    static constexpr int kMost = kLiveCascades + kShadowLamps;
    int count() const { return lamps_ && lamps_->wanted() ? kMost : kLiveCascades; }
    static constexpr bool of_lamp(int k) { return k >= kLiveCascades; }
    bool draws(int k) const { return of_lamp(k) ? lamps_ && lamps_->draws(k - kLiveCascades) : sun_.draws(k); }
    bool reaches(int k, const float at[3], float radius) const {
        return of_lamp(k) ? lamps_ && lamps_->reaches(k - kLiveCascades, at, radius) : sun_.reaches(k, at, radius);
    }
    void planes(int k, float out[6][4]) const { of_lamp(k) ? lamps_->planes(k - kLiveCascades, out) : sun_.planes(k, out); }
    template <class T>
    void add(int k, const T& c) { of_lamp(k) ? lamps_->add(k - kLiveCascades, c) : sun_.add(k, c); }

private:
    WorldLiveShadows& sun_;
    WorldLampShadows* lamps_;
};

} // namespace castlemist::render
