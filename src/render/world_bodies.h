/// @file
/// @brief What WorldView keeps of the bodies on a map (castlemist/render/world_bodies.h): the models, and the
///        round shadow under them. Nothing of it is made before the first body comes.
///
/// In Shader and In-game WorldActors draws them; in the other looks ActorLayer alone.
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <memory>
#include <vector>

#include "castlemist/render/world_bodies.h"

#include "actor_layer.h"
#include "world_actors.h"

namespace castlemist::render {

class WorldBodies {
public:
    /// A body's number for CineActorDraw::model, -1 when the card refuses it. @p actors gets its shaders.
    int add(ID3D11Device* dev, WorldActors& actors, int w, int h, const WorldBodyModel& body, const GameVals& vals);
    /// All of them away, off the card too.
    void clear(WorldActors& actors);
    void show(WorldActors& actors, std::vector<CineActorDraw> bodies, const WorldRoundShadow& shadow);
    /// The others beside them, WorldView::show_creatures.
    void show_others(WorldActors& actors, std::vector<CineActorDraw> bodies, std::vector<WorldRoundShadow> shadows);
    int round() const { return round_; }
    bool any() const { return !shown_.empty(); }

    /// The shadow on what is drawn so far: @p depth is its depth, which must not be bound as a target.
    void draw_shadow(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* depth, const WorldCamera& cam, int w, int h);
    /// The bodies in Castlemist's own shaders, WorldActors's passes 1 and 2.
    void draw_plain(const ActorLayer::Frame& f, int pass);

private:
    bool make_shadow(ID3D11Device* dev);
    void draw_shadow(ID3D11DeviceContext* ctx, const WorldRoundShadow& shadow, ID3D11ShaderResourceView* depth, const WorldCamera& cam, int w, int h);
    void join(WorldActors& actors);

    std::shared_ptr<ActorLayer> layer_;
    std::vector<CineActorDraw> own_, others_, shown_;   ///< the third: both, as they are drawn
    WorldRoundShadow shadow_;
    std::vector<WorldRoundShadow> othersShadows_;
    int round_ = 0;
    bool shadowFailed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> mix_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> noDepth_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
};

} // namespace castlemist::render
