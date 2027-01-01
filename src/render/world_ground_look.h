/// @file
/// @brief Two looks of the map window's collision that cost nothing until they are asked for: each triangle in the
///        colour of its kind of ground (world/ground_kinds.h), and the walls you can not see, see-through with edges.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).
#pragma once

#include "castlemist/world/ground_kinds.h"
#include "world_draw.h"

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <vector>

namespace castlemist::render {

/// @brief The collision meshes of upload_collision, drawn with a colour for each triangle.
class GroundLook : InstancedBatch {
public:
    /// Notes what each triangle of @p c is made of, in the order upload_collision keeps them.
    void take(const castlemist::world::Collision& c, castlemist::world::GroundTable t);
    void forget();
    /// @p only: a place in GroundTable::kinds, the others are left out; -1 = all.
    void choose(bool on, int only);
    bool on() const { return on_; }
    /// The first call makes the shaders and sends the triangles' kinds. False: it can not draw here.
    bool ready(ID3D11Device* dev, ID3D11DeviceContext* ctx);
    int cull(const std::vector<InstCPU>& insts, const std::vector<MeshGPU>& meshes, const WorldCamera& cam, float farD,
             const float planes[6][4]);
    /// With the world's constants (b0), triangle list, depth and raster state bound. Returns the draw calls.
    int paint(ID3D11Device* dev, ID3D11DeviceContext* ctx, size_t& tris);

private:
    castlemist::world::GroundTable table_;
    std::vector<uint8_t> kinds_;                  ///< of every triangle of every mesh, until they are sent
    std::vector<std::array<float, 3>> first_of_;  ///< [0]: a mesh's first triangle in kinds_ (goes in the instance's tint)
    bool on_ = false, failed_ = false, changed_ = true;
    int only_ = -1;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> palette_, kindBuf_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> kindSrv_;
};

/// @brief One corner of a see-through wall, in map space.
struct WallVtx {
    float pos[3];
    float edge[3];   ///< 0 at the edge opposite corner k, 1 at corner k; 1 more where that edge is inside a flat face
};
/// @brief The walls you can not see of @p c, three corners a triangle.
std::vector<WallVtx> unseen_wall_mesh(const castlemist::world::Collision& c);

/// @brief Draws them.
class WallLook {
public:
    void take(const castlemist::world::Collision& c) { verts_ = unseen_wall_mesh(c); vb_.Reset(); }
    void forget() { verts_.clear(); vb_.Reset(); }
    void show(bool on) { on_ = on; }
    bool on() const { return on_; }
    /// With the world's constants (b0), triangle list and raster state bound; sets blend and depth. Returns the draw calls.
    int paint(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11BlendState* blend, ID3D11DepthStencilState* noWrite, size_t& tris);

private:
    std::vector<WallVtx> verts_;
    bool on_ = false, failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vb_;
};

} // namespace castlemist::render
