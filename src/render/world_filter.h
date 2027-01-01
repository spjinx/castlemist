/// @file
/// @brief The game's colour filter in the Map window: the glow, the tint, the saturation and the colour table of the env
///        chunk's `effect` slots, drawn over the finished picture as the client does it (docs/research/gw2-colour-filter.md).
///
/// Each environment block stores three slots: 0 by day, 1 by night, 2 under water. The zones the camera stands in and the
/// map's own block are mixed by weight, number by number, and one set of numbers filters the picture. The first half of
/// this header needs no Direct3D.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <map>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_prep.h"

#include "detail/shader_compile.h"

namespace castlemist::render {

/// @brief How much of slot 0, 1 and 2 counts at day weight @p day (world_day_weight): under water only slot 2.
std::array<float, 3> filter_slot_weights(float day, bool underWater);

/// @brief How much zone @p z counts at map-space point @p p: the most any of its shapes gives, 0 outside them all.
float env_zone_weight(const castlemist::model::Extractor::MapEnvZone& z, const float p[3]);

/// @brief A block that counts at a place, and how much. The weights add up to 1.
struct EnvPart {
    const castlemist::model::Extractor::MapEnvZone* zone = nullptr;   ///< null: the map's own block
    float w = 0;
};
/// @brief The blocks of @p sky that count at map-space point @p p: its zones there, and the map's own for what they leave.
///        The client uses these weights for light, haze, filter and water alike.
std::vector<EnvPart> env_parts(const castlemist::model::Extractor::MapSky& sky, const float p[3]);

/// @brief One set of filter numbers, mixed from blocks and slots.
struct FilterMix {
    float glow[3] = {0, 0, 0}, glowLevel[3] = {0, 0, 0}, glowAmplify = 0;
    float saturation = 0;
    float tint[3] = {0, 0, 0}, tintTarget[3] = {0, 0, 0}, tintAmount = 0, tintFocus = 0;
    std::map<uint32_t, float> tables;   ///< colour table file -> its weight
    float noTable = 0;                  ///< the weight of the slots without a table (they keep the colours)
    bool added = false;                 ///< the glow is added to the picture instead of screened over it (the map's choice)

    /// Adds @p e at weight @p w.
    void add(const castlemist::model::Extractor::MapEnvEffect& e, float w);

    bool glows() const;    ///< any glow colour above 1/512
    bool tints() const;    ///< a tint above 1/512, or a saturation outside 0.98 .. 1.02
};

/// @brief The filter of @p sky where the blocks @p parts (env_parts) count. The numbers of a map without effects change nothing.
FilterMix mix_filter(const castlemist::model::Extractor::MapSky& sky, const std::vector<EnvPart>& parts, float day, bool underWater);
/// @brief The same with the camera at @p p.
FilterMix mix_filter(const castlemist::model::Extractor::MapSky& sky, const float p[3], float day, bool underWater);

/// @brief A colour table: 256 x 16 RGBA, 16 slices of blue side by side, red along x and green down.
using FilterTable = std::vector<uint8_t>;
constexpr int kFilterTableW = 256, kFilterTableH = 16;
/// @brief The table that changes nothing.
FilterTable plain_filter_table();
/// @brief @p mix's tables added by weight; one that is not in @p loaded counts as the plain one. Empty: none is loaded.
FilterTable mix_filter_tables(const FilterMix& mix, const std::map<uint32_t, FilterTable>& loaded);

/// @brief The colour tables any block of @p sky names, each once.
std::vector<uint32_t> filter_table_ids(const castlemist::model::Extractor::MapSky& sky);

/// @brief The filter's pass over a finished frame.
class WorldFilter {
public:
    static std::vector<ShaderText> shader_texts();

    /// A new map: its environment, no tables yet.
    void set(const castlemist::model::Extractor::MapSky& sky);
    /// Gives up every Direct3D object (a new device).
    void reset();
    /// Keeps @p t when the map names it as a colour table and it is one.
    void take_table(const CappedTexture& t);

    /// Filters @p target, a @p w x @p h picture, in place. @p parts: the blocks that count at the camera (env_parts).
    /// Leaves its own targets, shaders and states bound. @return the draw calls; 0: the numbers change nothing here and
    /// the picture is untouched. @p glowOf: the picture the glow is made of, of the same size (null: @p target's).
    int draw(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, int w, int h,
             const std::vector<EnvPart>& parts, float day, bool underWater, ID3D11ShaderResourceView* glowOf = nullptr);

private:
    bool create(ID3D11Device* dev);
    bool resize(ID3D11Device* dev, ID3D11Texture2D* picture);
    bool upload_table(ID3D11Device* dev, ID3D11DeviceContext* ctx, const FilterMix& mix);

    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Target {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11RenderTargetView> rtv;
        ComPtr<ID3D11ShaderResourceView> srv;
    };
    castlemist::model::Extractor::MapSky sky_;   ///< only what mix_filter reads of the map's own block
    std::vector<uint32_t> wanted_;
    std::map<uint32_t, FilterTable> tables_;
    std::map<uint32_t, float> tableMix_;   ///< the weights tableTex_ was made with
    size_t tableCount_ = 0;                ///< and how many tables were there

    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> psDown_, psBlur_, psCombine_;
    ComPtr<ID3D11Buffer> cb_;
    ComPtr<ID3D11SamplerState> clamp_;
    ComPtr<ID3D11BlendState> rgbOnly_;
    ComPtr<ID3D11DepthStencilState> noDepth_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11Texture2D> tableTex_;
    ComPtr<ID3D11ShaderResourceView> tableSrv_;
    Target scene_, small_[2];
    int w_ = 0, h_ = 0;
};

} // namespace castlemist::render
