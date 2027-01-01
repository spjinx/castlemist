/// @file
/// @brief The sun's live shadows near the camera (docs/research/gw2-engine-last-picture.md, section 3): two depth
///        pictures of what casts, drawn as the sun sees it, for the shaders that light by the sun
///        (world_live_shadows_hlsl.h). Behind them the map's baked shadow (world_shadows.h) goes on.
///
/// Each frame: begin(), add() what casts, draw(). Without begin(), or with it off, nothing is bound and the shaders give
/// what they gave without live shadows.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include "castlemist/render/world_view.h"

#include "detail/math.h"
#include "world_shadow_casters.h"

namespace castlemist::render {

inline constexpr int kLiveCascades = 2;
inline constexpr int kLiveSize = 2048;              ///< points a side of each picture
inline constexpr float kLiveReach = 5000.0f;        ///< how far from the camera they go, map units
inline constexpr float kLiveDepth = 20000.0f;       ///< the depth of the sun's box; three quarters of it lie before the middle
inline constexpr float kLiveSlack = 0.00025f;       ///< of that depth: how far behind a caster a place is still lit
inline constexpr UINT kLiveShadowsSlot = 7;         ///< b7 of the pixel shader
inline constexpr UINT kLiveShadowsTexture = 18;     ///< t18, one layer a picture
inline constexpr UINT kLiveShadowsSampler = 9;

/// @brief What one of the pictures covers.
struct LiveCascade {
    float at[3] = {0, 0, 0};                         ///< the middle of its ball, moved to a whole point of the picture
    float radius = 0;
    float far_to = 0;                                ///< the distance from the camera it is made for
    float slack = kLiveSlack;
    float u[4] = {}, v[4] = {}, w[4] = {};           ///< (P, 1) . u, v, w: the place in the picture and the depth, 0 to 1
    Mat4 viewProj{};                                 ///< the same for drawing, row-vector
    float point() const { return 2 * radius / kLiveSize; }   ///< a point of the picture in map units
};
/// @brief Where picture @p i of @p n ends: half way between even steps and steps that grow by the same factor.
float live_split(float nearDist, float farDist, int i, int n);
/// @brief The smallest ball around the piece of the view from @p a to @p b away, on the view's middle line.
/// @param diagonal how far a corner of the view is off that line, at distance 1.
/// @return its middle's distance; @p radius does not hang on where the camera is or looks.
float live_ball(float a, float b, float diagonal, float& radius);
/// @brief The pictures for camera @p cam and the sun toward @p sun (any length but 0).
void live_cascades(const WorldCamera& cam, float aspect, const float sun[3], LiveCascade (&out)[kLiveCascades]);

/// @brief Which picture counts at a place, and how much: 1 whole, less beside the next one, or the baked one after the last.
struct LiveShare {
    int cascade = -1;     ///< -1: only the baked shadow
    float share = 0;
};
LiveShare live_share(const LiveCascade (&c)[kLiveCascades], const float sun[3], const float cam[3], const float p[3]);

class WorldLiveShadows {
public:
    /// Forgets the pictures and the device's objects.
    void reset() { *this = WorldLiveShadows{}; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        int w = 1, h = 1;
        bool on = false;
        float sun[3] = {0, 0, 0};   ///< toward it; 0: there is none
        float influence = 0;        ///< the hour's shadowInfluence; -1: it has no shadows
        double clock = 0;           ///< the view's
        bool every = false;         ///< draw every picture: this frame is kept or measured
    };
    /// @brief Starts a frame: works out the pictures and unbinds the last ones. While frames follow each other the far one
    ///        is drawn every other time.
    /// @return whether this frame has the full cost (true too when it is off).
    bool begin(const Frame& f);
    bool wanted() const { return wanted_; }         ///< this frame has live shadows: add() what casts, then draw()
    /// Whether picture @p k is drawn this frame.
    bool draws(int k) const { return wanted_ && draws_[k]; }
    const LiveCascade& cascade(int k) const { return now_[k]; }
    /// The six planes around what picture @p k takes casters from (frustum_planes).
    void planes(int k, float out[6][4]) const;
    /// Whether the shadow of a ball falls into picture @p k and is at least a point wide.
    bool reaches(int k, const float at[3], float radius) const;
    /// Adds what casts to picture @p k.
    template <class T>
    void add(int k, const T& c) { lists_[k].add(c); }
    /// @brief Draws the pictures and binds them. The caller sets its targets and states again. @return the draw calls.
    int draw(ID3D11DeviceContext* ctx, const TextureCache& textures, const PlantCB* wind);
    bool shown() const { return shown_; }           ///< they are bound
    /// Binds the sampler again: the game's own materials take every slot.
    void bind_sampler(ID3D11DeviceContext* ctx) const {
        if (shown_) ctx->PSSetSamplers(kLiveShadowsSampler, 1, sampler_.GetAddressOf());
    }
    void unbind(ID3D11DeviceContext* ctx);
    size_t size() const { return lists_[0].size() + lists_[1].size(); }   ///< what was added since begin()
    ShadowCasterPass& caster() { return pass_; }    ///< what draws them, for the lamps' pictures as well

private:
    bool create(ID3D11Device* dev);

    ID3D11Device* made_ = nullptr;
    bool ok_ = false, wanted_ = false, shown_ = false;
    bool draws_[kLiveCascades] = {}, have_[kLiveCascades] = {};
    bool rested_ = true;                 ///< the far picture was left as it was in the last frame
    LiveCascade now_[kLiveCascades];     ///< of the pictures as they are, or will be after draw()
    float sun_[3] = {0, 0, 0}, eye_[3] = {0, 0, 0}, fwd_[3] = {0, 0, 0}, influence_ = 0;
    double clock_ = 0;
    ShadowCasterList lists_[kLiveCascades];
    ShadowCasterPass pass_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv_[kLiveCascades];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
};

} // namespace castlemist::render
