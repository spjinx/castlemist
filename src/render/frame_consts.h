/// @file
/// @brief Constants for many draws, filled in ordinary memory and sent to the card in one go.
///
/// A draw then only names its place in the big buffer (Direct3D 11.1's constant buffer offsets). Without them each
/// part gets a small buffer of its own as it is bound.
///
/// @warning Not a public header -- internal to `src/render/`.
#pragma once

#include <d3d11_1.h>
#include <wrl/client.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace castlemist::render {

/// One thread's constants of a frame.
class ConstRoom {
public:
    static constexpr size_t kPlace = 256;   ///< offsets count in 16 registers
    static size_t places(size_t bytes) { return (bytes + kPlace - 1) & ~(kPlace - 1); }
    /// @p bytes at place @p at, zeros behind them up to the next place; good until the next call.
    uint8_t* room(size_t bytes, uint32_t& at);
    /// room() with @p bytes of @p from in it; its place.
    uint32_t put(const void* from, size_t bytes);
    /// The last room() keeps only its first @p bytes.
    void shorten(uint32_t at, size_t bytes) { used_ = at + places(bytes); }
    void clear() { used_ = 0; }
    size_t used() const { return used_; }
    const uint8_t* data() const { return bytes_.data(); }

private:
    std::vector<uint8_t> bytes_;
    size_t used_ = 0;
};

/// The buffer they go to, one list after the other until it is full.
class FrameConsts {
public:
    static constexpr size_t kMostBound = 65536;   ///< what one draw can see: 4096 registers
    enum class To : int { Vs, VsMany, Ps, Both };   ///< VsMany: any number of bytes, so without offsets a few sizes do
    /// @p rooms to the card, all in one Map. They must stay as they are until the last bind(). @p small: as without offsets.
    void send(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::vector<const ConstRoom*>& rooms, bool small = false);
    /// Binds the @p bytes at place @p at of the @p room th of them as constants @p slot.
    void bind(ID3D11Device* dev, ID3D11DeviceContext* ctx, To to, UINT slot, size_t room, uint32_t at, size_t bytes);
    uint32_t writes = 0;   ///< buffers filled, ever
    size_t bytes() const { return size_; }

private:
    ID3D11Buffer* small_one(ID3D11Device* dev, size_t bytes, To to, UINT slot);
    std::vector<const ConstRoom*> rooms_;
    std::vector<size_t> first_;   ///< where each begins in big_
    Microsoft::WRL::ComPtr<ID3D11Buffer> big_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> ctx1_;   ///< null: no offsets
    size_t size_ = 0, used_ = 0;
    bool asked_ = false, sent_ = false;   ///< sent_: the rooms are in big_
    std::unordered_map<size_t, Microsoft::WRL::ComPtr<ID3D11Buffer>> small_[4];   ///< by slot and size
};

} // namespace castlemist::render
