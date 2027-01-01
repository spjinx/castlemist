/// @file
/// @brief The map's baked sun shadow in WorldView: the depth picture on the graphics card, bound for the shaders that
///        light by the sun (world_shadows_hlsl.h), and taken out of the game shaders' light buffer.
///
/// Off, or without a picture, nothing is bound and nothing is drawn: the shaders read zeros and the sun stays whole.
/// The picture keeps 16 bits a pixel; it goes up a few megabytes a frame, so a large one does not hold the window.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>

#include "castlemist/render/world_view.h"

namespace castlemist::render {

inline constexpr UINT kWorldShadowsSlot = 5;         ///< its pixel shader constant buffer slot; the HLSL says b5
inline constexpr UINT kWorldShadowsTexture = 16;     ///< t16 the depths, t17 the averaged copy
inline constexpr UINT kWorldShadowsSampler = 8;

class WorldShadows {
public:
    /// Forgets the picture and the device's objects (a new world, perhaps on a new device).
    void reset();
    /// @brief The picture to draw; null: none. It is let go once the graphics card has it.
    void set(std::shared_ptr<const WorldShadowMap> map);
    void show(bool on) { on_ = on; }
    bool on() const { return on_; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        int h = 1;
        bool lit = true;          ///< the look has a sun to shadow (not Geometry)
        float influence = 0;      ///< the hour's shadowInfluence
        bool all = false;         ///< send the whole picture now, however long it takes
    };
    /// @brief Sends a part of a new picture, fills the buffer and binds everything for the frame's shaders.
    void begin(const Frame& f);
    /// Lets go of what begin() bound: another view draws next with the same context.
    static void unbind(ID3D11DeviceContext* ctx);
    /// @brief Takes the shadowed part of the sun (@p sun toward it, @p sunColor with the shine in w) out of the game's
    ///        light buffer @p target, from the frame's normals and depth.
    void darken_light_buffer(ID3D11DeviceContext* ctx, const WorldCamera& cam, int w, int h, ID3D11RenderTargetView* target,
                             ID3D11ShaderResourceView* normals, ID3D11ShaderResourceView* depth, const float sun[4],
                             const float sunColor[4], float encode);

    bool loading() const { return on_ && map_ != nullptr && !failed_; }   ///< a part is still to be sent
    bool shown() const { return shown_; }              ///< the last frame had shadows
    bool have() const { return ready_; }
    bool failed() const { return failed_; }            ///< the graphics card cannot hold it
    size_t bytes() const { return bytes_; }
    /// For the game's own shaders that test the shadow themselves: depth and depth squared, or null.
    ID3D11ShaderResourceView* moments() const { return shown_ && small_ ? smallSrv_.Get() : nullptr; }
    /// The client's WorldToShadowA..D for that picture.
    const float (&rows() const)[4][4] { return rows_; }

private:
    bool create(ID3D11Device* dev);
    void send(ID3D11DeviceContext* ctx, uint32_t rows);
    void make_small(ID3D11Device* dev, ID3D11DeviceContext* ctx);

    std::shared_ptr<const WorldShadowMap> map_;
    uint32_t width_ = 0, height_ = 0, sent_ = 0;
    float rows_[4][4] = {};
    bool on_ = false, ready_ = false, shown_ = false, small_ = false, failed_ = false;
    float smallStep_ = 1, unitsPerPixel_ = 1;
    size_t bytes_ = 0;

    ID3D11Device* made_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv_, smallSrv_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_, passCb_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_, psSmall_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> subtract_;
};

} // namespace castlemist::render
