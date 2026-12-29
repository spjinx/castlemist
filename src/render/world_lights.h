/// @file
/// @brief The lights of a map in WorldView: the ones the map places itself (its `lght` chunk) and the ones its props
///        carry (MODL lightData), with the game's own maths: colour, reach, falloff, spot cones and flicker.
///
/// The strongest and nearest lights in view, up to kMaxWorldLights, go into one constant buffer. The Materials
/// shaders read it as they shade (kWorldLightsHlsl); the game's shaders read a light buffer, into which one more
/// full-screen pass adds the same lights. There are no shadows, and a spot's pattern picture is not used. With
/// Effects off the count in the buffer is 0 and nothing else is done.
///
/// How the game does it, and what is proven: docs/research/gw2-map-lighting.md, "The light maths".
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <map>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_view.h"
#include "castlemist/world/map_light.h"
#include "detail/math.h"

namespace castlemist::render {

// ---- the maths (pure; the curves are in world/map_light.h) ----

/// @brief What a light's flicker remembers from frame to frame.
struct LightFlicker {
    float gust = 0;
    // The wandering kind (curveType & 0x40000).
    uint32_t seed = 1;
    float walked = 0, rate = 0, lastRate = 0, since = 0, value = 0;
};

using LightCurve = castlemist::model::Extractor::MapLightCurve;

/// @brief One state of a placed light. The file stores two, for day and for night.
struct LightState {
    float color[3] = {0, 0, 0};   ///< red, green, blue, 0..1
    float intensity = 0;          ///< as stored: one less than the strength (-1 is off)
    float nearDistance = 0, farDistance = 0;
    bool steady = false;          ///< file flag 2: the curve is not used
};

/// @brief A placed light's strength now: (curve + stored) x amplitude; stored + 1 for a steady one or without @p curve.
float light_strength(const LightState& s, const LightCurve* curve, double time, float dt, LightFlicker& f);

/// @brief A light as it shines in one frame.
struct ShownLight {
    float pos[3] = {0, 0, 0};
    float color[3] = {0, 0, 0};   ///< times the strength
    float nearDistance = 0;       ///< full strength up to here,
    float farDistance = 0;        ///< falling evenly to 0 here
    bool spot = false;
    float dir[3] = {0, 0, 1};     ///< spot: where it shines, unit
    float inner = 0, outer = 0;   ///< spot: half angles, radians
};

/// @brief What @p l gives a surface at @p p that faces @p n (unit): the shader's result, for tests.
void light_at(const ShownLight& l, const float p[3], const float n[3], float rgb[3]);

/// @brief The game's ranking of a light seen from @p eye, without its part for lights ahead (that one would make lights
///        come and go as the camera turns).
float light_score(const ShownLight& l, const float eye[3]);

struct LightPick {
    uint32_t light = 0;
    float score = 0;
    float fade = 1;               ///< 1, falling to 0 towards the first light that found no room
};

/// @brief The best @p most of @p lights whose sphere is in the frustum @p planes, best first.
std::vector<LightPick> pick_lights(const std::vector<ShownLight>& lights, const float eye[3], const float planes[6][4], size_t most);

// ---- the drawing ----

inline constexpr size_t kMaxWorldLights = 48;
inline constexpr UINT kWorldLightsSlot = 4;      ///< its pixel shader constant buffer slot; kWorldLightsHlsl says b4

class WorldLights {
public:
    /// Forgets every light and the device's objects (a new world, perhaps on a new device).
    void reset();
    /// @brief The lights the map places.
    void set_placed(const castlemist::model::Extractor::MapLights& lights);
    /// @brief The lights scene model @p m carries, at its placements. Again for the same model: replaced.
    void add(uint32_t m, const std::vector<EffectLightCPU>& lights, const std::vector<Mat4>& placements);

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        const float (*planes)[4] = nullptr;
        int w = 1, h = 1;
        double clock = 0;         ///< WorldView::set_time
        bool on = false;          ///< Effects, in a look that shows them
        bool props = true;        ///< the Props layer: its lights go with it
        bool night = false;
    };
    /// @brief Chooses the frame's lights and fills the buffer (still unbound).
    void begin(const Frame& f);
    /// @brief Binds the buffer for the Materials shaders; @p lit false: one without lights (the water's mirror picture).
    void bind(ID3D11DeviceContext* ctx, bool lit);
    /// @brief Adds the lights to the game's light buffer @p target, from the frame's normals and depth.
    void add_to_light_buffer(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* normals,
                             ID3D11ShaderResourceView* depth, float encode);

    int known() const { return static_cast<int>(placed_.size() + carried_.size()); }
    int shown() const { return shown_; }
    bool flickers() const { return flickers_; }   ///< a light of the last frame changes with time

private:
    struct Placed {
        LightState state[2];
        float mean[2] = {0, 0};
        ShownLight at;            ///< its place and cone
        int curve = -1;
        LightFlicker flicker;
    };
    struct Carried { uint32_t model = 0; ShownLight light; };
    bool create(ID3D11Device* dev);

    std::vector<Placed> placed_;
    std::vector<LightCurve> curves_;
    std::vector<Carried> carried_;
    std::vector<ShownLight> all_;     ///< the frame's candidates
    std::vector<int> from_;           ///< by candidate: its index in placed_, or -1
    int shown_ = 0;
    bool flickers_ = false;
    double clock_ = -1;

    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, passCb_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_;
    float near_ = 1, far_ = 2;
};

} // namespace castlemist::render
