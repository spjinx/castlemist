/// @file
/// @brief The volume lights of a map (`lght` volumeLights): boxes that hold the light of many lamps, worked out ahead of
///        time, as a grid of small bricks in four pictures. The lamps they were made from (file flag 2) are not drawn.
///
/// What the pictures hold and how the game reads them: docs/research/gw2-map-lighting.md, "Volume lights".
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_view.h"

namespace castlemist::render {

using MapVolumeLight = castlemist::model::Extractor::MapVolumeLight;

/// @brief Where a volume light is, in the shader's words.
struct VolumeGrid {
    float lo[3] = {}, hi[3] = {};     ///< the box, map space
    float start[3] = {};              ///< the corner of the first cell: one cell outside the box
    float cell = 0;                   ///< side of a cell
    float cells[3] = {};              ///< how many cells the box takes, with one more on each side
    float slice = 0;                  ///< cells along a side of one layer in the pictures
    float columns = 0;                ///< layers beside each other
};
/// @brief False when the numbers of @p v cannot be a box.
bool volume_grid(const MapVolumeLight& v, VolumeGrid& out);

/// @brief A picture as the graphics card takes it.
struct VolumePicture {
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0, height = 0, pitch = 0;
    std::vector<uint8_t> bytes;
};
/// @brief Reads a volume light's picture: ATEX with DXT1, DXT5 or BC7 blocks, or a DDS with 32 or 8 bits a point. False
///        with the reason in @p why.
bool read_volume_picture(const std::vector<uint8_t>& file, VolumePicture& out, std::string& why);

class WorldVolumeLights {
public:
    using Read = std::function<std::vector<uint8_t>(uint32_t)>;
    /// @brief How to read a file of the archive; called on a thread of its own. Without it there are no volume lights.
    void read_with(Read read) { read_ = std::move(read); }
    /// @brief The map's volume lights. Forgets the last ones and what is on the device.
    void set(const std::vector<MapVolumeLight>& lights);
    /// @brief Reads the pictures of those around @p at (map x, y) now, without a thread, and shows them in full.
    void settle(const float at[2]);

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const WorldCamera* cam = nullptr;
        const float (*planes)[4] = nullptr;
        int w = 1, h = 1;
        float day = 1;            ///< world_day_weight
        double now = 0;           ///< real seconds
        float at[2] = {0, 0};     ///< the place looked at: volume lights take part around it, as lamps do
        bool still = false;       ///< a picture that is kept: all the way on or off
        ID3D11RenderTargetView* target = nullptr;     ///< the game's light buffer
        ID3D11ShaderResourceView* normals = nullptr, *depth = nullptr;
        float encode = 1;
    };
    /// @brief Adds the volume lights in view to the light buffer. Leaves no render target bound. @return the draw calls.
    int draw(const Frame& f);
    /// @brief One is on its way up or down, or being read: the owner draws again.
    bool busy() const { return busy_; }
    int known() const { return static_cast<int>(lights_.size()); }
    int shown() const { return shown_; }
    size_t bytes() const { return bytes_; }   ///< of the pictures on the device

private:
    struct Pictures { VolumePicture color, way, bricks, there; };
    struct Job;
    struct Light {
        VolumeGrid grid;
        float strength[2] = {0, 0};   ///< by day, by night
        uint32_t files[4] = {0, 0, 0, 0};
        bool failed = false;
        std::shared_ptr<const Pictures> read;   ///< until it is on the device
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv[4];
        float sizes[4] = {};          ///< sides of color and bricks, width and height of there
        float weight = 0;
    };
    bool create(ID3D11Device* dev);
    bool upload(ID3D11Device* dev, Light& l);
    bool wants(const Light& l, const float at[2]) const;
    void take_job();
    static void read_job(Job& job, const Read& read);
    std::shared_ptr<Job> job_of(size_t i) const;

    Read read_;
    std::vector<Light> lights_;
    std::shared_ptr<Job> reading_;
    int shown_ = 0;
    size_t bytes_ = 0;
    bool busy_ = false, started_ = false;
    double now_ = 0;

    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> add_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> smooth_, point_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
};

} // namespace castlemist::render
