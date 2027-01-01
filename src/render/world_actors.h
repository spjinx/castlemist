/// @file
/// @brief The actors of a cinematic in WorldView's Shader and In-game looks: each on the
///        game's own shaders, posed by a palette of its own and faded by an opacity. One the
///        game's shaders cannot draw goes to ActorLayer (the Materials look).
///
/// The game's skinned shaders take 255 bones at most, and a large creature has more. So a
/// model is cut (cut_actor): each part names only its own bones, and gets only their poses.
/// The parts have a WorldGamePass and a light buffer of their own, apart from the map's.
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"

#include "actor_layer.h"
#include "stage_fx_run.h"
#include "world_game.h"
#include "world_game_light.h"
#include "world_lamp_shadows.h"
#include "world_live_shadows.h"
#include "world_night.h"

namespace castlemist::render {

/// The most bones a part may name: what the game's skinned shaders hold.
inline constexpr size_t kActorPartBones = 255;

/// Some meshes of an actor's model that share one draw state.
struct ActorPart {
    ModelPreview model;            ///< the meshes, their bone numbers into `bones`; and as many materials
    std::vector<uint32_t> bones;   ///< the model's bones the part uses
    int mesh = -1;                 ///< ModelMeshCPU::sourceIndex of one of them: they show and hide together
};
/// @p m's meshes at full detail, by the bone that shows them (ModelMeshCPU::visBone) and by at most
/// @p most bones a part. A mesh with more is cut between its triangles. Bones past the model's count
/// as its first.
std::vector<ActorPart> cut_actor(const ModelPreview& m, size_t most = kActorPartBones);
/// @p game with its samplers of the picture behind a surface (AMAT texture role 36: haze, glass) marked
/// as such (GameSamplerCPU::global 6), and in @p readers the materials (by position) that have one. @p game itself
/// when none has.
std::shared_ptr<const ModelPreview> mark_scene_readers(std::shared_ptr<const ModelPreview> game, std::set<uint32_t>& readers);
/// @p palette's rows (16 floats a bone) for @p bones.
std::vector<float> part_palette(const std::vector<float>& palette, const std::vector<uint32_t>& bones);

/// The light of a scene without a map, from where the camera is, as CineView draws it.
WorldTimeLight viewer_light(const std::array<float, 3>& rgb, const WorldCamera& cam);

class WorldActors {
public:
    /// False when the device refuses it: then no actor is ever drawn here.
    bool create(ID3D11Device* dev);
    /// What the two create() compile of their own, for compile_ahead().
    static std::vector<ShaderText> shader_texts();
    void resize(ID3D11Device* dev, int w, int h);
    /// The models and shaders the actors that stay in the Materials look draw with; CineActorDraw::model
    /// counts into it.
    void set_layer(std::shared_ptr<ActorLayer> layer) { layer_ = std::move(layer); }
    /// The game's shaders of actor @p actor, traced by @p game (its gameMaterials and textures), over
    /// the parts of its model. @p vals: the view's own uniforms.
    void add(ID3D11Device* dev, int actor, const std::vector<ActorPart>& parts, std::shared_ptr<const ModelPreview> game,
             const GameVals& vals);
    /// Before create(): the next models keep their materials' own normal pass, for light_with_map().
    void keep_normals() { pass_.keep_normals(true); }
    /// What the next frames show.
    void show(std::vector<CineActorDraw> actors) { actors_ = std::move(actors); }
    void set_floor(bool on, const std::array<float, 3>& at, float cell) { floor_ = on, floorAt_ = at, floorCell_ = cell; }
    /// The effects that play among the actors, drawn after them.
    void set_stage(std::shared_ptr<StageFx> stage) { stage_ = std::move(stage); }
    /// The light of a scene without a map; none: the map's.
    void set_light(const WorldTimeLight& light) { light_ = light; }
    const WorldTimeLight* light() const { return light_.have ? &light_ : nullptr; }
    /// In-game: the solid actors that cast (CineActorDraw::casts) stand in the map's own light buffer, with its corners,
    /// shine and lamps, and a fading one gets the same light by itself. Off: they have the sun and its live shadows only.
    void light_with_map(bool on) { withMap_ = on; }
    bool lit_with_map() const { return ok_ && withMap_ && !actors_.empty(); }
    bool any() const { return ok_ && (!actors_.empty() || floor_ || (stage_ && stage_->any())); }

    /// Whether actor @p actor draws on the game's shaders: 1 yes, 0 not yet (its textures are on their
    /// way), -1 never.
    int state(int actor, const TextureCache& tex);

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11DepthStencilView* dsv = nullptr;
        ID3D11Buffer* world = nullptr;      ///< the view's WorldCB
        const TextureCache* tex = nullptr;
        const WorldMaterialSettings* mat = nullptr;
        ID3D11RasterizerState* rs = nullptr;
        ID3D11DepthStencilState* dss = nullptr;
        ID3D11DepthStencilState* dssRead = nullptr;
        const GameFrame* game = nullptr;
        const GameVals* vals = nullptr;     ///< the light, for the light buffer
        const WorldCamera* cam = nullptr;
        int w = 0, h = 0;
        double time = 0.0;
        uint32_t steps = 0;                 ///< kStepLive and kStepTouch, when the sun's live shadows are bound;
                                            ///< with light_with_map() also kStepCorners, kStepLift and kStepShine
        const WorldLiveShadows* live = nullptr;
        CornerNumbers corners;
        /// Adds the lamps to a light buffer that is filled, from its normals and this depth. None: no lamps.
        std::function<void(const WorldGamePass&, ID3D11ShaderResourceView* depth, bool gloss)> lamps;
        ID3D11ShaderResourceView* depth = nullptr;   ///< dsv's, to read
    };
    /// First of all: where the actors stand, and in which pose.
    void place(const Frame& f);
    /// Adds the solid ones to the shadow pictures.
    void cast(ShadowPictures& to) const;
    /// Draws the normals of those that stand in the map's light buffer over @p map's, in @p f's depth buffer; their
    /// next draws read that buffer. @p gloss: as own_normals.
    void add_normals(const Frame& f, const WorldGamePass& map, bool gloss);
    /// The map's light buffer did not come about: they get one of their own after all.
    void part_from_map() {
        for (Item& i : items_) i.withMap = false;
    }
    /// Before the frame's own drawing: the light buffer of the other actors. Uses and clears the depth
    /// buffer, and leaves no target bound.
    void prepare(const Frame& f);
    /// What covers, then the floor: with the solid part of the scene.
    int draw_solid(const Frame& f, const Mat4& viewProj, size_t& tris);
    /// What lets light through, and the fading actors, the far ones first: over the water.
    int draw_through(const Frame& f, size_t& tris);
    int drawn_game() const { return game_; }        ///< actors the last frame drew on the game's shaders
    int drawn_plain() const { return plain_; }      ///< and in the Materials look

private:
    struct Actor {
        bool given = false;
        struct Part {
            uint32_t slot = 0;
            std::vector<uint32_t> bones;
            int mesh = -1;
            bool scene = false;   ///< it shows the picture behind it, bent
        };
        std::vector<Part> parts;
    };
    struct Item {   ///< one actor of the frame
        const CineActorDraw* a = nullptr;
        Mat4 world{};
        bool onGame = false;
        bool withMap = false;    ///< its light is in the map's buffer
        float d2 = 0.0f;
        struct P { uint32_t slot; std::vector<float> pose; bool scene; };
        std::vector<P> parts;
    };
    static std::vector<WorldGamePass::PrepassInst> prepass_of(const std::vector<const Item*>& items);
    void light_of(const Frame& f, const std::vector<const Item*>& items, uint32_t steps, ID3D11DepthStencilView* dsv, ID3D11ShaderResourceView* depth);
    int draw_item(const Frame& f, const Item& i, bool blended, size_t& tris);
    bool fade_targets(const Frame& f);
    ID3D11ShaderResourceView* scene_behind(const Frame& f);
    ActorLayer::Frame layer_frame(const Frame& f) const;

    bool ok_ = false;
    WorldGamePass pass_;
    WorldGameLight gameLight_;      ///< the light buffer when it has shadows in it
    std::shared_ptr<StageFx> stage_;
    std::shared_ptr<ActorLayer> layer_;
    std::vector<Actor> known_;
    uint32_t next_ = 0;             ///< the next free slot of pass_
    std::vector<CineActorDraw> actors_;
    std::vector<Item> items_;
    bool floor_ = false;
    std::array<float, 3> floorAt_{};
    float floorCell_ = 100.0f;
    WorldTimeLight light_;
    bool withMap_ = false;
    const WorldGamePass* map_ = nullptr;   ///< whose light buffer Item::withMap means, this frame
    int game_ = 0, plain_ = 0;
    // A fading actor: drawn whole, then the picture before it laid back over it.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> before_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> beforeSrv_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> ownDsv_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> ownDepth_;
    // The picture so far, for what shows it bent.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> scene_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneSrv_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> backVs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> backPs_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> backBlend_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
};

} // namespace castlemist::render
