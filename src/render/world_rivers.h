/// @file
/// @brief WorldView's rivers: the ribbons of world/water_shape.h drawn with the Materials look's water light, or with
///        the game's own river shaders (In-game), or as plain water (Geometry).
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include "castlemist/render/world_prep.h"
#include "castlemist/world/water_shape.h"

#include "detail/shader_compile.h"
#include "world_game.h"
#include "world_materials.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace castlemist::render {

class WorldRivers {
public:
    /// The shader and its states; false when one cannot be made (no rivers then, nothing else suffers).
    bool create(ID3D11Device* dev);
    /// The shaders create() takes, for compile_ahead().
    static std::vector<ShaderText> shader_texts();
    /// Drops the last map and takes @p s's rivers that have a shape.
    void set_world(ID3D11Device* dev, const castlemist::world::WorldScene& s);
    /// The game's material of river WorldWaterGameLoad::river, once it is traced.
    void add_game(const WorldWaterGameLoad& l);
    /// Builds what add_game() brought, at most @p budgetMs long (0: all). Returns how many still wait.
    int prepare(ID3D11Device* dev, const GameVals& vals, double budgetMs);
    /// Whether any river can draw with the game's shaders once its textures are in.
    bool any_game() const;

    enum class Look : uint8_t { Flat, Materials, Game };
    struct Frame {
        Look look = Look::Materials;
        ID3D11DeviceContext* ctx = nullptr;
        ID3D11Device* dev = nullptr;
        ID3D11Buffer* worldCb = nullptr;        ///< WorldCB (b0)
        ID3D11SamplerState *wrap = nullptr, *clamp = nullptr;
        ID3D11RasterizerState* rs = nullptr;
        ID3D11BlendState* blend = nullptr;      ///< alpha blending
        ID3D11DepthStencilState *dss = nullptr, *dssNoWrite = nullptr;
        const TextureCache* textures = nullptr;
        const float (*planes)[4] = nullptr;     ///< frustum_planes, 6
        const float* camPos = nullptr;
        float farD = 0;
        double clock = 0;
        bool srgb = true;                       ///< colour textures decode sRGB
        const WorldGamePass* light = nullptr;   ///< Game: the pass whose light buffer has the frame's light
        const GameFrame* game = nullptr;        ///< Game: the frame's values, ScreenDims as the water's
        ID3D11ShaderResourceView *sceneDepth = nullptr, *sceneColour = nullptr;
    };
    /// Adds the rivers in view to the light pre-pass: lava and quicksand are lit like the ground. Asks @p f for the camera.
    void add_to_prepass(const Frame& f, std::vector<WorldGamePass::PrepassInst>& to) const;
    /// Draws the rivers in view, far ones first. One whose game material is not ready draws in the Materials look.
    /// Leaves blending off and the depth state at @p f.dss. Returns the draw calls.
    int draw(const Frame& f, size_t& tris);

    bool empty() const { return rivers_.empty(); }
    int count() const { return static_cast<int>(rivers_.size()); }
    int shown() const { return shown_; }           ///< last draw()
    int shown_game() const { return shownGame_; }  ///< of those, with the game's shaders
    int failed_game() const { return failedGame_ + game_.models_failed(); }
    size_t bytes() const { return bytes_ + game_.gpu_bytes(); }

private:
    struct Reach {
        UINT first = 0, count = 0;
        float lo[3] = {}, hi[3] = {}, centre[3] = {}, radius = 0, depthMax = 0;
        uint32_t picture = 0;
    };
    struct River {
        castlemist::world::RiverShape shape;   ///< its vertices go once the game's material is built or failed
        uint32_t source = 0;                   ///< index in the scene
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb, ib;
        std::vector<Reach> reaches;
        float centre[3] = {}, radius = 0;
        std::shared_ptr<const GameMaterial> material;   ///< traced, waiting for prepare()
        std::shared_ptr<const ModelPreview> preview;    ///< what the game pass was built from
        bool gameGiven = false, gameBuilt = false;
    };
    int draw_own(const Frame& f, const River& r, size_t& tris);

    std::vector<River> rivers_;
    std::vector<size_t> order_;
    WorldGamePass game_;
    bool gameTried_ = false, gameOk_ = false;
    int shown_ = 0, shownGame_ = 0, failedGame_ = 0;
    size_t bytes_ = 0;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
};

/// @brief River @p shape as a model for the game pass: a mesh and a copy of the traced material @p c a reach, with the
///        values the game gives each (`rvrtint`, `rvropac`, `rvrbmin`, ...) and the flow as moving texture sets.
std::shared_ptr<ModelPreview> river_game_model(const castlemist::world::RiverShape& shape, const GameMaterial& c);

} // namespace castlemist::render
