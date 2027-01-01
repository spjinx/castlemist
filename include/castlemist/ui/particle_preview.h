/// @file
/// @brief The Particle viewer's live preview: a model's baked effects run by the
///        reference sim (castlemist::fxsim) and drawn as sprites into an image.
/// @ingroup ui
///
/// What it is built on. The format decoding is Castlemist's own: the MODL effect
/// chunks (extract, ParticleEmitterCPU and friends), the client's per-particle
/// maths (castlemist::fx, each function a transcription of a client routine) and
/// the reference sim that runs them (castlemist::fxsim::Sim). The classic preview
/// draws that sim's particles on the model's Direct3D view (src/render/particles.cpp);
/// this file draws the same particles the same way, on the CPU, into an RGBA image
/// the shell shows: the same sprite alignment per client case, the same texture
/// sub-rectangle and flipbook cell, the same colour, and each cloud material's own
/// blend function, read from its AMAT render state.
///
/// What is approximated is listed in Scene::notes, every line marked UNPROVEN, and
/// shown in the viewer's notes area.
///
/// Nothing here touches a window or Direct3D. Scene building and rendering are
/// pure and tested headless (tests/test_ui_shell_map_particles.cpp); the Player
/// runs them on its own thread, so a heavy effect never blocks the UI.

#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/fxsim/sim.h"
#include "castlemist/skillfx/body_look.h"

namespace castlemist::ui::pview {

/// An RGBA8888 image, rows top to bottom.
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    bool empty() const { return w <= 0 || h <= 0 || rgba.empty(); }
};

// ------------------------------------------------------------------ blend --

/// A blend factor, numbered as bgfx numbers them in a render-state word
/// (BGFX_STATE_BLEND_*, the layout src/render/game_material.cpp decodes).
enum class Factor : uint8_t {
    Zero = 1, One, SrcColor, InvSrcColor, SrcAlpha, InvSrcAlpha, DstAlpha, InvDstAlpha, DstColor, InvDstColor
};

/// How an emitter's sprites meet the frame: result = sprite * src + frame * dst.
struct Blend {
    Factor src = Factor::One, dst = Factor::One;
    bool from_material = false;  ///< false: the material has no render state, so the additive stand-in
    bool exact = true;           ///< false: the state asks for something the preview does not run
    /// 2 when the material's own pixel shader writes 2 x texture x colour (ModelMaterialCPU::colourTimesTwo).
    float colour_gain = 1;
    /// The shader's own rule for colour and opacity, where it is known: then not colour_gain.
    castlemist::extract::SpriteLaw law;
};
/// The colour blend of a bgfx render-state word (bits 12-27: the factors, 28-33:
/// the equations). Without a state, or with no blend bits, the additive stand-in.
/// A factor past InvDstColor (alpha saturate, the blend constant) or an equation
/// other than add is drawn as its nearest plain factor and marked not exact.
Blend blend_of_state(bool has_state, uint64_t state);
/// "Additive (One, One)", "Premultiplied alpha (One, InvSrcAlpha)", ...
std::string blend_label(const Blend& b);

// ---------------------------------------------------------------- textures --

/// A cloud material's diffuse texture, reduced to at most kTextureSize on its
/// longer side, with its mip chain (level 0 first).
struct Texture {
    uint32_t file_id = 0;
    int source_w = 0, source_h = 0;  ///< the decoded texture's size
    std::vector<Image> mips;
};
inline constexpr int kTextureSize = 256;
/// Null for an empty or malformed texture.
std::shared_ptr<const Texture> make_texture(const ModelTextureCPU& t);

// ------------------------------------------------------------------ scene --

/// One sim emitter (SimInput::emitters order) as the preview draws it.
struct SceneEmitter {
    int cloud = -1;
    int material = -1;                       ///< the cloud's material slot, or -1
    std::shared_ptr<const Texture> texture;  ///< null: the soft round sprite stands in
    Blend blend;
    bool distortion = false;  ///< a refraction emitter: not drawn (src/render/particles.cpp, fxIsDistortion)
};

/// Everything the preview needs of one model, built once off the UI thread.
struct Scene {
    uint32_t file_id = 0;
    fxsim::SimInput input;
    std::vector<SceneEmitter> emitters;  ///< parallel to input.emitters
    std::vector<EffectLightCPU> lights;
    // What the camera frames: the particles' reach over the first seconds.
    float centre[3] = {0, 0, 0};
    float radius = 1;
    float ground = 0;  ///< the grid's z (under the lowest point of that reach; up is -Z)
    // Counts, for the notes and the details.
    int silent = 0;   ///< of the periodic ones: make nothing here, without wind and standing still
    int periodic = 0, bursts = 0, mesh_emitters = 0, distortion = 0, streaks = 0, bolts = 0;
    /// What this preview approximates or leaves out for this model. Every line
    /// starts with "UNPROVEN: ".
    std::vector<std::string> notes;
};
/// The scene of @p model (its clouds, emitters, lights, cloud materials and their
/// textures), framed by a short run of the sim. Never null; a model without
/// particle emitters gives a scene with no emitters and a note saying so.
std::shared_ptr<const Scene> make_scene(const ModelPreview& model, uint32_t file_id = 0);

/// A sim of @p scene as this preview runs it: in still air, and never left empty for that (fxsim::Sim::set_filled).
fxsim::Sim preview_sim(const Scene& scene, uint32_t seed, bool stats = false);

// ----------------------------------------------------------------- render --

/// An orbit camera about the scene's centre. It stands as the model view's at home
/// (render::home_view): at yaw 0 and pitch 0 the eye looks along +Y with -Z, the
/// game's up, up and +X to the right.
struct Camera {
    float yaw = 0.45f;      ///< radians about the upright axis
    float pitch = 0.22f;    ///< radians above the horizon, clamped to +-1.5
    float distance = 2.6f;  ///< in scene radii
    float fov_y = 0.9f;     ///< radians, as the classic view's kMainFovY
    /// A shake puts the eye this far to the side and up, inches; what it looks at stays.
    std::array<float, 2> shake{};
};

struct RenderOptions {
    bool grid = true;      ///< a ground grid at Scene::ground
    bool markers = true;   ///< a small cross at each emitter's origin
    /// The additive moderation the classic preview applies to every sprite's
    /// alpha (g_fxIntensity, src/render/detail/state.h).
    float intensity = 0.55f;
    int max_sprites = 6000;            ///< sprites drawn per frame; more are thinned evenly
    uint64_t max_pixels = 3000000;     ///< sprite pixels shaded per frame; the rest of the frame's sprites are skipped
};

struct RenderStats {
    int live = 0;           ///< particles in the frame
    int drawn = 0;          ///< sprites drawn (lights included)
    int thinned = 0;        ///< left out by max_sprites
    int over_budget = 0;    ///< left out by max_pixels
    int hidden = 0;         ///< distortion emitters and emitters switched off
    uint64_t pixels = 0;    ///< sprite pixels shaded
};

/// Draws @p particles of @p scene into @p out (@p w x @p h, opaque). @p shown is
/// per emitter (a size mismatch draws all), as the classic solo mask.
void render(const Scene& scene, const std::vector<fxsim::Particle>& particles, const Camera& camera,
            const std::vector<bool>& shown, const RenderOptions& options, int w, int h, Image& out, RenderStats& stats);

// ----------------------------------------------------------------- player --

/// The fixed sim step, as the classic preview's seek and the browser's statistics use.
inline constexpr float kStep = 1.0f / 60.0f;
/// Sim steps run per drawn frame at most; time past that is dropped (the effect
/// slows down rather than the frame rate collapsing) and counted in Stats::late_steps.
inline constexpr int kMaxStepsPerFrame = 8;
/// The image's longer side at most; the preview is scaled up from it.
inline constexpr int kMaxImageSide = 640;

struct PlayerStats {
    uint64_t scene_serial = 0;   ///< +1 per set_scene
    uint64_t frame_serial = 0;   ///< +1 per drawn frame
    float time = 0;              ///< sim seconds
    bool paused = false;
    float speed = 1;
    uint32_t seed = 1;
    bool looping = false;        ///< the effect is replayed when it runs out (burst-only models)
    int loops = 0;               ///< replays so far
    RenderStats render;
    size_t dropped = 0;          ///< spawns past fxsim::kMaxParticles
    // Cost, over about the last second.
    float sim_ms = 0, sim_ms_max = 0;        ///< per drawn frame, all its steps
    float render_ms = 0, render_ms_max = 0;
    float fps = 0;
    uint64_t late_steps = 0;     ///< sim steps dropped by kMaxStepsPerFrame since the scene was set
    int width = 0, height = 0;
};
/// One line for the status area and the log: "60 fps, sim 0.21 ms (max 0.6), draw
/// 3.4 ms (max 5.1), 812 live, 812 drawn, 640 x 400".
std::string cost_line(const PlayerStats& s);

/// Runs a scene on its own thread: steps the sim at kStep, draws each frame, and
/// keeps the newest one for the UI thread to take. Every setter may be called from
/// the UI thread at any time and returns at once.
class Player {
public:
    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    /// A new scene (or null: nothing to play), started from t = 0.
    void set_scene(std::shared_ptr<const Scene> scene);
    void set_paused(bool paused);
    bool paused() const;
    void restart();                    ///< from t = 0 with the current seed
    void set_seed(uint32_t seed);      ///< and restarts
    void set_speed(float factor);      ///< clamped to 0.05 .. 8
    void seek(float seconds);          ///< pauses and re-runs from 0 to that time
    void set_loop(bool on);            ///< replay a burst-only effect when it has run out (default on)
    void set_shown(std::vector<bool> shown);
    void set_options(bool grid, bool markers);
    /// The shakes of the view that belong to the effect, each with its seconds from the effect's start.
    void set_shakes(std::vector<std::pair<skillfx::CameraShake, float>> shakes);
    void set_shaking(bool on);         ///< whether they move the view (default off)
    void set_size(int w, int h);       ///< the image size asked for (scaled down to kMaxImageSide)
    void orbit(float dyaw, float dpitch);
    void zoom(float factor);           ///< distance *= factor, clamped
    void reset_camera();
    Camera camera() const;

    /// The newest frame, if one was drawn since the last call.
    bool take_frame(Image& out);
    PlayerStats stats() const;

private:
    void run();
    struct State;
    std::unique_ptr<State> s_;
    std::thread thread_;
};

// ---------------------------------------------------------------- details --

/// One emitter as the viewer's details show it.
inline constexpr int kCardPicture = 108;   ///< the side of a card's picture, px: twice what the window draws it on

struct EmitterCard {
    std::string title;      ///< "Emitter 0  -  cloud 0"
    std::string kind;       ///< "camera-facing sprite", "mesh particle (drawn as a sprite)", ...
    std::string texture;    ///< "file 123456, 512 x 512" or "none: the soft round sprite stands in"
    std::string blend;      ///< blend_label
    std::string spawn;      ///< "every 0.05 s, 1 to 2 per group: about 30 a second"
    std::string lifetime;   ///< "0.8 to 1.2 s"
    std::string looping;    ///< "continuous" or "one burst (the preview replays it)"
    std::string colour;     ///< "#ffcc88 to #ff2200, opacity preset 3"
    std::string size;       ///< "half-size 4.0 to 9.0 over the life"
    Image thumb;            ///< the sprite's texture cell over a checker, at most kCardPicture px
    Image colour_strip;     ///< colour and opacity over the life, left to right
    Image size_plot;        ///< half-size X over the life
    bool drawn = true;      ///< false for a distortion emitter
    std::string note;       ///< why it is not drawn, or what stands in
};
std::vector<EmitterCard> emitter_cards(const Scene& scene);

/// The mean colour (RGBA, 0..1, alpha with its curve) and half-size X of
/// @p e's particles at life fraction @p t: the sim's own appearance rule with
/// every range at its middle.
void emitter_appearance(const ParticleEmitterCPU& e, float t, float rgba[4], float& size_x);

} // namespace castlemist::ui::pview
