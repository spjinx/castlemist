/// @file
/// @brief Draws the shapes of castlemist/render/world_changes.h over the finished world.
///
/// It costs nothing until it is given some, and nothing again when they are taken away.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).
#pragma once

#include "castlemist/render/world_changes.h"
#include "world_draw.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace castlemist::render {

class ChangeLook {
public:
    using Shapes = std::vector<WorldChangeShape>;
    void set(std::shared_ptr<const Shapes> shapes);
    bool on() const { return shapes_ && !shapes_->empty(); }
    /// With the world's constants (b0) bound; sets the rest. @p props and @p models are the map's own. Returns the draw calls.
    int paint(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::vector<InstCPU>& props, const std::vector<MeshGPU>& models,
              const WorldCamera& cam, float farD, const float planes[6][4], ID3D11BlendState* blend, ID3D11DepthStencilState* noWrite,
              ID3D11DepthStencilState* normal, size_t& tris);

private:
    bool make(ID3D11Device* dev);
    void place_all(ID3D11Device* dev, const std::vector<InstCPU>& props);

    /// The shapes of one colour and strength.
    struct Group {
        std::array<float, 3> color{};
        float solid = 0;
        std::vector<InstCPU> props;    ///< of the map's meshes
        std::vector<InstCPU> own;      ///< of meshes_
    };
    std::shared_ptr<const Shapes> shapes_;
    std::vector<Group> groups_;
    std::vector<MeshGPU> meshes_;
    size_t waiting_ = 0;               ///< props whose model is not in yet
    bool placed_ = false, failed_ = false;
    InstancedBatch batch_, own_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
};

} // namespace castlemist::render
