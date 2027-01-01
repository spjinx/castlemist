/// @file
/// @brief The actors of a cinematic, drawn by Castlemist's own shaders: textured (the
///        Materials look) or plain (Geometry), posed by a palette and faded by an opacity.
///        CineView draws every actor with it; WorldActors those the game's shaders cannot draw.
///
/// The view's camera, light and fog come from its own WorldCB (world_view_shaders.h).
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/render/cine_view.h"

#include "detail/math.h"
#include "detail/shader_compile.h"
#include "world_draw.h"
#include "world_materials.h"
#include "world_props.h"

namespace castlemist::render {

/// The see-through state of each WorldAlpha (null for those that cover); the target's alpha is kept.
bool make_alpha_blends(ID3D11Device* dev,
                       Microsoft::WRL::ComPtr<ID3D11BlendState> (&out)[static_cast<int>(WorldAlpha::Count)]);

/// What the material pass needs of a model's materials (as WorldView::add_models).
void take_materials(MeshGPU& mesh, const ModelPreview& m, const std::vector<uint8_t>& tinted = {});

class ActorLayer {
public:
    /// The shaders and states. False when the device refuses one.
    bool create(ID3D11Device* dev);
    /// What create() compiles, for compile_ahead().
    static std::vector<ShaderText> shader_texts();
    /// A model, prepared with its skin. Its number, or -1.
    int add(ID3D11Device* dev, const ModelPreview& model, const PreparedModel& prep);
    bool has(int model) const { return model >= 0 && static_cast<size_t>(model) < meshes_.size(); }

    /// What it draws for @p model, for its shadow; null: nothing.
    const MeshGPU* mesh(int model) const { return has(model) && meshes_[static_cast<size_t>(model)].gpu.ok ? &meshes_[static_cast<size_t>(model)].gpu : nullptr; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        ID3D11Buffer* world = nullptr;         ///< the view's WorldCB
        const TextureCache* textures = nullptr;
        const WorldMaterialSettings* mat = nullptr;
        double time = 0.0;                     ///< moves the scrolling materials
        bool plain = false;                    ///< Geometry: no textures
    };
    /// @p pass 1: what covers; 2: what lets light through, and all of a fading actor.
    /// Leaves its own shaders and states bound.
    void draw(const Frame& f, const CineActorDraw& a, int pass);

    /// The glow of @p a over its picture, whoever drew that: only on what covers, and only where @p a is seen.
    void draw_glow(const Frame& f, const CineActorDraw& a);

    /// A plain floor with a grid through @p at, fading out far away.
    void draw_floor(ID3D11DeviceContext* ctx, const Mat4& viewProj, const float cam[3], float reach,
                    const std::array<float, 3>& at, float cell);

private:
    struct Mesh {
        MeshGPU gpu;
        UINT bones = 0;
    };
    bool palette(const Frame& f, const std::vector<float>& pal);
    const Mesh* bind(const Frame& f, const CineActorDraw& a, const float (&tint)[4]);

    std::vector<Mesh> meshes_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_, floorVs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_, plainPs_, glowPs_, floorPs_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> inst_, noSkin_, cbMat_, cbSkin_, cbFloor_, pal_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> palSrv_;
    UINT palCap_ = 0;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> wrap_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rs_, overRs_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> dss_, dssRead_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_[static_cast<int>(WorldAlpha::Count)];
};

} // namespace castlemist::render
