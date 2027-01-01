/// @file
/// @brief How long the graphics card works on two spans of a frame, without waiting for it.
///
/// @warning Not a public header -- internal to `src/render/`.

#pragma once

#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>

namespace castlemist::render {

class WorldGpuClock {
public:
    void reset() { *this = WorldGpuClock{}; }
    /// Counts from nothing again.
    void restart() { frames_ = 0, ++run_; }

    /// Starts a frame; not measured while the card still owes the last ones.
    void begin(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
        open_ = nullptr;
        Slot& s = slots_[next_];
        if (!s.sure) {
            const D3D11_QUERY_DESC sure{D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, at{D3D11_QUERY_TIMESTAMP, 0};
            bool ok = SUCCEEDED(dev->CreateQuery(&sure, &s.sure));
            for (auto& q : s.at) ok = ok && SUCCEEDED(dev->CreateQuery(&at, &q));
            if (!ok) return;
        }
        if (s.waiting && !collect(ctx, s)) return;
        open_ = &s;
        s.marks = 0;
        s.run = run_;
        ctx->Begin(s.sure.Get());
    }
    /// The start or end of a span: four a frame.
    void mark(ID3D11DeviceContext* ctx) {
        if (open_ && open_->marks < open_->at.size()) ctx->End(open_->at[open_->marks++].Get());
    }
    void end(ID3D11DeviceContext* ctx) {
        if (!open_) return;
        ctx->End(open_->sure.Get());
        open_->waiting = true;
        open_ = nullptr;
        next_ = (next_ + 1) % slots_.size();
    }

    /// The quickest of the last frames in ms: a card at rest or busy with other programs is slower, and the frames before
    /// those had less of the map in them. 0 without any.
    float best_ms() const {
        const auto n = std::min(static_cast<std::ptrdiff_t>(frames_), static_cast<std::ptrdiff_t>(last_.size()));
        return n > 0 ? *std::min_element(last_.begin(), last_.begin() + n) : 0;
    }
    /// How many were measured.
    int frames() const { return frames_; }

private:
    struct Slot {
        Microsoft::WRL::ComPtr<ID3D11Query> sure;
        std::array<Microsoft::WRL::ComPtr<ID3D11Query>, 4> at;
        size_t marks = 0;
        unsigned run = 0;
        bool waiting = false;
    };
    bool collect(ID3D11DeviceContext* ctx, Slot& s) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT sure{};
        if (ctx->GetData(s.sure.Get(), &sure, sizeof sure, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return false;
        s.waiting = false;
        UINT64 t[4] = {};
        for (size_t k = 0; k < s.marks; ++k)
            if (ctx->GetData(s.at[k].Get(), &t[k], sizeof t[k], D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return true;
        if (sure.Disjoint || !sure.Frequency || s.marks != 4 || s.run != run_ || t[1] < t[0] || t[3] < t[2]) return true;
        const float ms = static_cast<float>(static_cast<double>(t[1] - t[0] + t[3] - t[2]) * 1000.0 / static_cast<double>(sure.Frequency));
        last_[static_cast<size_t>(frames_++) % last_.size()] = ms;
        return true;
    }
    std::array<Slot, 4> slots_;
    Slot* open_ = nullptr;
    size_t next_ = 0;
    unsigned run_ = 0;
    std::array<float, 30> last_{};
    int frames_ = 0;
};

} // namespace castlemist::render
