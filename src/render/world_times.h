/// @file
/// @brief What each part of WorldView's frame costs: processor time, graphics card time, work done.
///
/// Off, mark() is one test of a bool and no query exists. On (WorldView::bench with
/// GW2_MAPWIN_PARTS), every part gets a timestamp and a statistics query.
///
/// The card's own time stamps also count the time it waits for the next command. So bench() measures
/// twice: as the frame runs, and with the card kept busy by other work until the whole frame is in its
/// queue. Only the second one is the work of the card.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::render {

/// What the game pass handed to D3D11, counted as it goes.
struct WorldDrawCounts {
    uint32_t draws = 0;    ///< draw calls
    uint32_t writes = 0;   ///< buffers filled
    uint32_t binds = 0;    ///< materials (shaders, textures, buffers) set
    WorldDrawCounts operator-(const WorldDrawCounts& o) const { return {draws - o.draws, writes - o.writes, binds - o.binds}; }
};

class WorldTimes {
public:
    struct Part {
        const char* name = "";
        float cpuMs = 0, gpuMs = 0;
        uint64_t triangles = 0, pixels = 0;   ///< put in, and shaded
        WorldDrawCounts counts;
    };

    bool on() const { return on_; }
    void turn(bool on) { on_ = on; }
    /// The frame begins with the part @p name; @p counts is read at every mark.
    void begin(ID3D11Device* dev, ID3D11DeviceContext* ctx, const WorldDrawCounts* counts, const char* name);
    /// The part before ends, @p name begins. A name that comes back adds to its part.
    void mark(const char* name) {
        if (on_ && ctx_) next(name);
    }
    /// The frame ends. read() waits for the card and gives the parts in order; empty when the clock was not steady.
    void end();
    std::vector<Part> read();

private:
    void next(const char* name);
    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Query> stamp, stats;
        const char* name = "";
        std::chrono::steady_clock::time_point at;
        WorldDrawCounts counts;
    };
    bool on_ = false;
    ID3D11Device* dev_ = nullptr;
    ID3D11DeviceContext* ctx_ = nullptr;
    const WorldDrawCounts* counts_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D11Query> steady_;
    std::vector<Slot> slots_;
    size_t used_ = 0;
};

/// Keeps the card busy for about a given time, so that what comes next waits in its queue.
class WorldBallast {
public:
    /// Work for about @p ms. False when it could not be made.
    bool queue(ID3D11Device* dev, ID3D11DeviceContext* ctx, float ms);

private:
    float time_one(ID3D11Device* dev, ID3D11DeviceContext* ctx);
    void draw(ID3D11DeviceContext* ctx);
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    float oneMs_ = 0;
};

/// The middle of each part over several frames, as a table: one line a part, then the sums.
std::string world_times_table(const std::vector<std::vector<WorldTimes::Part>>& frames,
                              const std::vector<std::vector<WorldTimes::Part>>& busy, uint64_t screenPixels);

} // namespace castlemist::render
