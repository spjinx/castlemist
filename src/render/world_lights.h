/// @file
/// @brief The lights of a map in WorldView: the ones the map places itself (its `lght` chunk) and the ones its props
///        carry (MODL lightData), with the game's own maths: colour, reach, falloff, spot cones, pictures and flicker.
///
/// A placed lamp has a state for day and one for night, mixed by the hour. Those around the place the camera looks at
/// take part, and the kPlacedLights that reach the camera best are on; the props' lamps have kCarriedLights places of
/// their own. What is on goes into one constant buffer. The Materials shaders read it as they shade
/// (world_lights_hlsl.h); the game's shaders read a light buffer, into which one more full-screen pass adds the same
/// lights. The three best spots that throw a shadow may have one (shades(); world_lamp_shadows.h draws it). With Effects off
/// the count in the buffer is 0 and nothing else is done.
///
/// How the game does it, and what is proven: docs/research/gw2-map-lighting.md, "The light maths".
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/render/world_view.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/map_light.h"
#include "detail/math.h"

namespace castlemist::render {

class TextureCache;

// ---- the maths (pure; the curves are in world/map_light.h) ----

/// @brief What a light's flicker remembers from frame to frame.
struct LightFlicker {
    float gust = 0;
    // The wandering kind (curveType & 0x40000).
    uint32_t seed = 1;
    float walked = 0, rate = 0, lastRate = 0, since = 0, value = 0;
};

using LightCurve = castlemist::model::Extractor::MapLightCurve;

/// @brief How strong a light a prop carries is while the prop plays its clips, on the map's clock as they are.
struct LightRun {
    struct In {
        int clip = -1;
        float stored = 0;                 ///< the light's own strength, for a clip that does not say
        bool told = false, hasTrack = false;
        castlemist::granny::Curve curve;
        float initial[4] = {0, 0, 0, 0};
        std::vector<float> hides;         ///< when its bone comes and goes (extract::visible_at)
    };
    castlemist::world::PropPlay play;
    std::vector<float> durations;         ///< seconds, by clip
    std::vector<In> in;                   ///< for each of the play's clips

    float strength(double clock) const;
    /// Over the clip that goes round.
    float mean() const;
};

/// @brief A light a prop carries, and what its clips do to it; no `run`: it shines evenly.
struct PropLight : EffectLightCPU {
    PropLight() = default;
    PropLight(const EffectLightCPU& l, std::shared_ptr<const LightRun> r = nullptr) : EffectLightCPU(l), run(std::move(r)) {}
    std::shared_ptr<const LightRun> run;
};

/// @brief What the clips of @p play do to light @p l of @p model: a bone the clip hides puts its light out, and a track of
///        kind 4 is the light's strength (all 62 lights of decorations that change with a state do it so).
LightRun light_run(const ModelPreview& model, const EffectLightCPU& l, castlemist::world::PropPlay play);
/// @brief Whether that differs from the light as the file has it.
bool light_changes(const LightRun& run);
/// @brief Whether it goes on changing while a clip runs.
bool light_moves(const LightRun& run);

/// @brief One state of a placed light. The file stores two, for day and for night.
struct LightState {
    float color[3] = {0, 0, 0};   ///< red, green, blue, 0..1
    float intensity = 0;          ///< as stored: one less than the strength (-1 is off)
    float nearDistance = 0, farDistance = 0;
    bool steady = false;          ///< file flag 2: the curve is not used
    float pos[3] = {0, 0, 0};
    float dir[3] = {0, 0, 1};     ///< spot: where it shines, unit
    float inner = 0, outer = 0;   ///< spot: half angles, radians
    uint32_t picture = 0;         ///< spot: the file of the picture in its light, 0 for none
};

/// @brief The state between @p night (@p day 0) and the one of the day (1), as the game mixes them. The picture jumps
///        half way.
LightState mix_light(const LightState& byDay, const LightState& night, float day);

/// @brief A placed light's strength now: (curve + stored) x amplitude; stored + 1 for a steady one or without @p curve.
///        Below 0 it takes light away.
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
    int picture = -1;             ///< spot: which of the map's light pictures, -1 for none
};

/// @brief What @p l gives a surface at @p p that faces @p n (unit), without its picture: the shader's result, for tests.
void light_at(const ShownLight& l, const float p[3], const float n[3], float rgb[3]);
/// @brief Where the light of spot @p l that goes to @p p passes its picture: 0..1 from the left and the top.
void light_picture_at(const ShownLight& l, const float p[3], float uv[2]);
/// @brief The right and the up of spot @p l's picture, unit: also of the depth picture its shadow is in.
void light_picture_axes(const ShownLight& l, Vec3& right, Vec3& up);
/// @brief How far the edge of that picture is off the middle at distance 1.
float light_picture_half(const ShownLight& l);
/// @brief The shine spot @p l gives there to someone at @p eye. @p gloss: 0..1, as the normals' alpha holds it.
float light_shine_at(const ShownLight& l, const float p[3], const float n[3], const float eye[3], float gloss);

/// @brief The game's ranking of a prop's light seen from @p eye, without its part for lights ahead (that one would make
///        lights come and go as the camera turns). The highest is the best.
float light_score(const ShownLight& l, const float eye[3]);

/// @brief Whether something of what spot @p l lights can be in the frustum @p planes.
bool spot_in_view(const ShownLight& l, const float planes[6][4]);

struct LightPick {
    uint32_t light = 0;
    float score = 0;
    float fade = 1;               ///< 1, falling to 0 towards the first light that found no room
};

/// @brief The best @p most of @p lights whose sphere is in the frustum @p planes, best first.
std::vector<LightPick> pick_lights(const std::vector<ShownLight>& lights, const float eye[3], const float planes[6][4], size_t most);

/// @brief The game's ranking of a placed light: how far it is, measured in its own reach, squared. The lowest is the best.
///        A spot is measured from the middle of its light.
float light_rank(const ShownLight& l, const float eye[3]);

/// @brief A placed light that wants to be on.
struct LightWish { uint32_t light = 0; float rank = 0; };

/// @brief Which placed lights are on: the best ones, as many as there are places. When all are taken a light must rank
///        10 % better than the worst one on to push it out. One goes, and the other comes, in kFade seconds.
class LightList {
public:
    explicit LightList(size_t places, float seconds) : places_(places), seconds_(seconds) {}
    void clear();
    /// @brief One frame, @p dt seconds after the last. A light that is not in @p wishes is off at once, and one that was
    ///        not there a frame ago is on at once. @p fresh: the best by rank alone, all in full, whatever was on before.
    void step(std::vector<LightWish> wishes, float dt, bool fresh);
    /// The lights that are on; LightPick::score is the rank, LightPick::fade how much of it there is.
    const std::vector<LightPick>& on() const { return on_; }
    bool moving() const { return moving_; }   ///< a light is on its way up or down

private:
    size_t places_;
    float seconds_;
    std::vector<LightPick> on_;
    std::vector<uint32_t> wanted_;    ///< what on_ is on its way to
    std::vector<uint8_t> known_;      ///< by light: it was a wish in the last frame
    bool moving_ = false;
};

// ---- the drawing ----

/// @brief How a shader finds the place of a pixel: eye + (first + x * right + y * down) * view depth.
struct LightRays { float eye[4], first[4], right[4], down[4]; };
LightRays light_rays(const WorldCamera& cam, int w, int h);

inline constexpr size_t kPlacedLights = 63, kCarriedLights = 27;   ///< the game's places
inline constexpr size_t kMaxWorldLights = kPlacedLights + kCarriedLights;
inline constexpr float kLightsAround = 15360;    ///< lamps take part this far east, west, north and south of the place looked at
inline constexpr float kLookAhead = 750;         ///< that place is so far ahead of a camera near the ground
inline constexpr UINT kWorldLightsSlot = 4;      ///< its pixel shader constant buffer slot; world_lights_hlsl.h says b4
inline constexpr UINT kLightPictureSlot = 19, kLightSamplerSlot = 10;   ///< t19, s10
inline constexpr int kLightPictureSide = 256;    ///< every light picture is brought to this size
inline constexpr size_t kMaxLightPictures = 32;  ///< a map's most: 12
inline constexpr int kShadowLamps = 3;           ///< spots with a shadow at the same time, as in the game
inline constexpr float kShadowFade = 5.0f;       ///< seconds a shadow comes and goes in

/// @brief A spot with a shadow. It keeps its place in shades() for as long as it has one.
struct LampShade {
    int lamp = -1;            ///< the placed lamp, -1 for none
    bool shines = false;      ///< it gives light in this frame: its depth picture is looked at
    ShownLight light;
    float strength = 0;       ///< how much of the shadow there is, 0..1
};

class WorldLights {
public:
    /// Forgets every light and the device's objects (a new world, perhaps on a new device).
    void reset();
    /// @brief The lights the map places.
    void set_placed(const castlemist::model::Extractor::MapLights& lights);
    /// @brief The lights scene model @p m carries, at its placements. Again for the same model: replaced, but for
    ///        @p more, which adds to them (placements that shine in another way).
    void add(uint32_t m, const std::vector<PropLight>& lights, const std::vector<Mat4>& placements, bool more = false);

    /// @brief The lamps that move, until the next call.
    void set_passing(const std::vector<CineLamp>& lamps);
    /// @brief The next frame has nothing of the last: no lamp comes or goes slowly, and each flickers from the start.
    void restart();

    /// @brief Which of the map's light groups are on, by their number in the map file (empty: all). A change takes
    ///        kLampFade seconds when @p fade, as in the game.
    void set_lit(const std::vector<uint8_t>& lit, bool fade);
    /// @brief A lamp is on its way up or down: the owner draws again.
    bool fading() const { return fading_; }
    static constexpr double kLampFade = 1.0;     ///< switched, or at the edge of kLightsAround
    static constexpr float kListFade = 0.25f;    ///< for a place among kPlacedLights

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        const float (*planes)[4] = nullptr;
        int w = 1, h = 1;
        double clock = 0;         ///< WorldView::set_time
        double now = 0;           ///< real seconds: a lamp goes out with Motion off too
        bool on = false;          ///< Effects, in a look that shows them
        bool props = true;        ///< the Props layer: its lights go with it
        float day = 1;            ///< world_day_weight
        float ahead = kLookAhead; ///< the place looked at is so far ahead
        bool baked = true;        ///< with the lamps whose light the volume lights hold (file flag 2)
        /// A picture that is kept: every lamp all the way on or off and at its mean strength, whatever was there before.
        bool still = false;
        bool shades = false;      ///< the depth pictures of shades() will be there
        const TextureCache* textures = nullptr;   ///< where the light pictures are, once decoded
    };
    /// @brief Chooses the frame's lights and fills the buffer (still unbound).
    void begin(const Frame& f);
    /// @brief Binds the buffer for the Materials shaders; @p lit false: one without lights (the water's mirror picture).
    void bind(ID3D11DeviceContext* ctx, bool lit);
    /// @brief Binds the light pictures' sampler again: the game's own materials take every slot.
    void bind_sampler(ID3D11DeviceContext* ctx);
    /// @brief Adds the lights to the game's light buffer @p target, from the frame's normals and depth.
    /// @param gloss the normals' alpha is the gloss: the spots shine
    void add_to_light_buffer(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, ID3D11ShaderResourceView* normals,
                             ID3D11ShaderResourceView* depth, float encode, bool gloss = false);

    int known() const { return static_cast<int>(placed_.size() + carried_.size()); }
    int shown() const { return shown_; }
    bool flickers() const { return flickers_; }   ///< a light of the last frame changes with time
    /// The files of the pictures in the spots' light.
    const std::vector<uint32_t>& pictures() const { return pictures_; }
    /// @brief The three spots in view that the game has a shadow for (file flags 0x20 and 0x40), best first;
    ///        LightPick::light counts the placed lamps.
    const std::vector<LightPick>& shadow_lamps() const { return shadowed_.on(); }
    /// @brief Those whose shadow is drawn here, of the last begin() (Frame::shades). One of file flag 0x40 without a
    ///        picture in the map file takes its place and has no shadow, as in the game.
    const LampShade (&shades() const)[kShadowLamps] { return shades_; }
    /// What placed lamp @p i is at the last frame's hour, at its mean strength.
    ShownLight lamp(uint32_t i) const;

private:
    struct Placed {
        LightState state[2];      ///< by day, by night
        LightState at;            ///< at the hour
        float mean = 0;           ///< its strength then
        bool spot = false;
        bool baked = false;
        bool casts = false;       ///< it takes one of the places for shadows,
        bool throws = false;      ///< and has one
        int picture = -1;
        int curve = -1;
        LightFlicker flicker;
        int group = -1;           ///< its light group in the map file
        bool lit = true;          ///< its group is on
        float weight = 1;         ///< how much of it is on: moves to 1 while it is lit and near the place looked at
    };
    /// Whose light it is, and what makes it flicker.
    struct Carried {
        uint32_t model = 0;                    ///< scene model
        float color[3] = {0, 0, 0};            ///< at strength 1
        std::shared_ptr<const LightRun> run;   ///< null: it shines evenly
    };
    bool create(ID3D11Device* dev);
    void set_hour(float day);
    void step_places(const Frame& f, float dt, bool fresh);
    bool near_enough(const Placed& p, const float at[2]) const;
    void draw_pictures(const Frame& f);
    void place_shades(bool on);

    std::vector<Placed> placed_;
    std::vector<LightCurve> curves_;
    std::vector<ShownLight> carried_;     ///< at their mean strength
    std::vector<Carried> carriedBy_;      ///< by carried_
    std::vector<ShownLight> passing_;     ///< set_passing; they share carried_'s places
    LightList list_{kPlacedLights, kListFade}, shadowed_{kShadowLamps, kShadowFade};
    LampShade shades_[kShadowLamps];
    float hour_ = -1;                 ///< what Placed::at is mixed for
    float around_[2] = {0, 0};        ///< the middle of the square
    bool started_ = false;            ///< a frame was drawn: later changes take their time
    int shown_ = 0;
    bool flickers_ = false, fading_ = false, negative_ = false;
    double now_ = 0;
    double clock_ = -1;

    std::vector<uint32_t> pictures_;
    std::vector<uint8_t> drawn_;      ///< by picture: it is in the array

    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, passCb_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_, psZero_, psCopy_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_, most_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> clamp_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> array_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> arraySrv_;
    float near_ = 1, far_ = 2;
};

} // namespace castlemist::render
