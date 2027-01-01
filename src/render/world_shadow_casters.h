/// @file
/// @brief Draws what casts a shadow into a depth picture, as a light sees it: the live shadows of the sun
///        (world_live_shadows.h) and those of the lamps (world_lamp_shadows.h).
///
/// Solid parts are depth only; leaves and fences keep their holes; plants bend in the wind and posed models take their
/// pose, as in the picture. See-through parts cast none. All copies of a frame go into one buffer.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "detail/math.h"
#include "detail/shader_compile.h"
#include "world_draw.h"
#include "world_game.h"

namespace castlemist::render {

/// @brief One placed model. Its shape is `game` when set (the model on the game's shaders), else `mesh`.
struct ShadowCaster {
    enum class Of : uint8_t { Map, Plain, Actors };   ///< whose slot `slot` is
    Of of = Of::Plain;
    uint32_t slot = 0;                                ///< two of one `of` and slot have the same shape
    const GameModelWorld* game = nullptr;
    const MeshGPU* mesh = nullptr;
    int lod = 0;
    const Mat4* world = nullptr;
    const std::vector<float>* pose = nullptr;         ///< pose_palette; null: as it was made
    const std::vector<int>* hidden = nullptr;         ///< parts of `mesh` left out (SubRange::mesh, ascending); such a one has a slot of its own
};
/// @brief A mesh in map space that covers fully: a piece of ground.
struct ShadowGround {
    ID3D11Buffer* vb = nullptr;   ///< begins with the place, three floats
    ID3D11Buffer* ib = nullptr;   ///< 32 bits an index
    UINT stride = 0, count = 0;
};

/// @brief What one depth picture shows. It borrows everything until it is drawn.
class ShadowCasterList {
public:
    void clear();
    void add(const ShadowCaster& c);
    void add(const ShadowGround& g) { ground_.push_back(g); }
    size_t size() const { return items_.size() + ground_.size(); }

private:
    friend class ShadowCasterPass;
    struct Group {
        ShadowCaster first;
        size_t key = 0;
        uint32_t copies = 0;
    };
    struct Item {
        uint32_t group;
        const Mat4* world;
        const std::vector<float>* pose;
    };
    std::vector<Group> groups_;   ///< by shape, LOD and whether it is posed
    std::vector<Item> items_;
    std::vector<ShadowGround> ground_;
    std::vector<int32_t> groupOf_[3];
};

class ShadowCasterPass {
public:
    static std::vector<ShaderText> shader_texts();
    void reset() { *this = ShadowCasterPass{}; }
    /// Makes the shaders and states. False when the device refuses one.
    bool create(ID3D11Device* dev);

    /// @brief One depth picture to draw.
    struct View {
        const ShadowCasterList* list = nullptr;
        ID3D11DepthStencilView* dsv = nullptr;   ///< cleared here
        int size = 0;                            ///< its sides
        Mat4 viewProj{};                         ///< row-vector
        bool clip = false;                       ///< what is nearer than its near plane casts nothing; else it still does
    };
    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        const TextureCache* textures = nullptr;
        const PlantCB* wind = nullptr;           ///< the frame's; null: plants stand still
    };
    /// Draws @p count pictures. Leaves no target bound; the caller sets its viewport and states again. @return the draw calls.
    int draw(const Frame& f, const View* views, size_t count);
    /// Whether something in @p l bends in the wind.
    static bool has_plants(const ShadowCasterList& l);

private:
    /// Which shaders a part needs: what moves it, whose vertices it has, and whether it has holes.
    enum Move { kStill, kPlant, kPosed, kMoves };
    static constexpr int pipe(int move, bool game, bool holes) { return (move * 2 + (game ? 1 : 0)) * 2 + (holes ? 1 : 0); }
    static constexpr int kPipes = kMoves * 4;
    static std::string source(int move, bool game, bool holes);

    struct Part {
        int pipe;
        const ShadowCasterList::Group* group;
        uint32_t first, count, from;            ///< indices; the first copy in the buffer
        ID3D11ShaderResourceView* holes;
        const float* sway;                      ///< a plant's four numbers
        float kind;
    };
    void parts_of(const Frame& f, const ShadowCasterList::Group& g, uint32_t from, std::vector<Part>& out) const;
    bool room(ID3D11Device* dev, Microsoft::WRL::ComPtr<ID3D11Buffer>& b, UINT& has, UINT bytes, bool bones);

    ID3D11Device* made_ = nullptr;
    bool ok_ = false;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_[kPipes];
    Microsoft::WRL::ComPtr<ID3D11InputLayout> il_[kPipes];
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_, clips_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> wrap_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> viewCb_, plantCb_, copies_, bones_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bonesSrv_;
    UINT copiesBytes_ = 0, bonesBytes_ = 0;
    std::vector<Part> parts_;                               ///< scratch, as the rest
    std::vector<float> bonesNow_;
    std::unordered_map<const void*, std::pair<uint32_t, uint32_t>> poseAt_;   ///< its first row in the buffer and its bones
    std::vector<uint32_t> next_;
};

} // namespace castlemist::render
