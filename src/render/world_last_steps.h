/// @file
/// @brief The In-game picture's last steps: the light adjustment, the sun's light rays and the smooth edges, over the
///        finished picture (docs/research/gw2-engine-last-picture.md).
///
/// The brightness the eye is used to lives here and not on the graphics card: the card measures the picture, the number
/// comes back a frame or two later, and eye_after() moves the memory towards it. So a test can follow it, and the window
/// knows when nothing moves any more.
///
/// @warning Not a public header -- internal to `src/render/` (and its tests).

#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "detail/shader_compile.h"
#include "world_picture_numbers.h"
#include "world_screen_pass.h"

namespace castlemist::render {

class WorldLastSteps {
public:
    static std::vector<ShaderText> shader_texts();
    /// Gives up every Direct3D object and what the eye is used to (a new device).
    void reset() { *this = WorldLastSteps{}; }
    /// The eye starts afresh (another map).
    void forget() { memory_ = -1; }

    struct Frame {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        ID3D11RenderTargetView* target = nullptr;   ///< the picture, changed in place; its alpha stays
        uint32_t steps = 0;                         ///< PictureStep bits
        EyeNumbers eye;
        double now = 0;                             ///< seconds
        bool settled = false;                       ///< the eye is used to this very picture; its memory stays as it is
        bool sun = false;                           ///< marks() was drawn to, and sunAt says where from
        float sunAt[2] = {0, 0};                    ///< 0..1 from the top left; may lie a little outside
    };
    /// The target for the sun card's marks at the picture's size, cleared; null when the device cannot.
    ID3D11RenderTargetView* marks(ID3D11Device* dev, ID3D11DeviceContext* ctx, int w, int h);
    /// @brief The light adjustment and then the rays, under the colour filter. Leaves no target bound.
    /// @return the draw calls; 0: the picture is untouched.
    int before_filter(const Frame& f);
    /// @brief The picture as it was before before_filter() (the filter's glow is made of it); null when that did nothing.
    ID3D11ShaderResourceView* original() const { return original_; }
    /// @brief The smooth edges, over the filtered picture. Leaves no target bound.
    int edges(const Frame& f);
    /// No light adjustment in this frame.
    void rest() { eyeOn_ = false; original_ = nullptr; }

    /// Whether the eye is still getting used to the last picture: more frames change it. Fetches what the card measured.
    bool adapting(ID3D11DeviceContext* ctx);
    float memory() const { return memory_; }   ///< below 0: nothing yet
    float seen() const { return seen_; }

private:
    bool ready(ID3D11Device* dev);
    bool take(const Frame& f, ID3D11Texture2D** picture);
    float look(const Frame& f, int& draws);
    void fetch(ID3D11DeviceContext* ctx, bool wait);

    ID3D11Device* made_ = nullptr;
    bool failed_ = false;
    ScreenPass pass_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> psQuarter_, psMean_, psEye_, psMask_, psRays_, psEdges_;
    ScreenTarget copy_[2], marks_, small_[2], mask_, light_;
    ID3D11ShaderResourceView* original_ = nullptr;

    static constexpr size_t kReads = 3;
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, kReads> read_;   ///< the measured brightness on its way here
    std::array<bool, kReads> waiting_{};
    size_t next_ = 0;
    bool eyeOn_ = false;
    float memory_ = -1, seen_ = -1;
    double at_ = 0;
};

} // namespace castlemist::render
