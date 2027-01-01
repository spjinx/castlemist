#include "frame_consts.h"

#include <algorithm>
#include <cstring>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

uint8_t* ConstRoom::room(size_t bytes, uint32_t& at) {
    const size_t whole = places(bytes);
    if (used_ + whole > bytes_.size()) bytes_.resize(std::max(bytes_.size() * 2, used_ + whole));
    at = static_cast<uint32_t>(used_);
    used_ += whole;
    uint8_t* p = bytes_.data() + at;
    std::memset(p + bytes, 0, whole - bytes);
    return p;
}

uint32_t ConstRoom::put(const void* from, size_t bytes) {
    uint32_t at;
    std::memcpy(room(bytes, at), from, bytes);
    return at;
}

void FrameConsts::send(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::vector<const ConstRoom*>& rooms, bool small) {
    rooms_ = rooms;
    first_.clear();
    sent_ = false;
    size_t bytes = 0;
    for (const ConstRoom* r : rooms) bytes += r->used();
    if (!bytes || small) return;
    if (!asked_) {
        asked_ = true;
        D3D11_FEATURE_DATA_D3D11_OPTIONS o{};
        if (FAILED(dev->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &o, sizeof o)) || !o.ConstantBufferOffsetting ||
            !o.MapNoOverwriteOnDynamicConstantBuffer || FAILED(ctx->QueryInterface(IID_PPV_ARGS(&ctx1_))))
            ctx1_.Reset();
    }
    if (!ctx1_) return;
    if (bytes > size_) {
        size_t size = std::max<size_t>(size_, 1u << 20);
        while (size < bytes * 2) size *= 2;   // two lists at least before it starts over
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(size);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        big_.Reset();
        size_ = 0;
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &big_))) {
            ctx1_.Reset();   // small ones from now on
            return;
        }
        size_ = used_ = size;
    }
    const bool over = used_ + bytes > size_;
    D3D11_MAPPED_SUBRESOURCE ms;
    if (FAILED(ctx->Map(big_.Get(), 0, over ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &ms))) return;
    if (over) used_ = 0;
    for (const ConstRoom* r : rooms) {
        std::memcpy(static_cast<uint8_t*>(ms.pData) + used_, r->data(), r->used());
        first_.push_back(used_);
        used_ += r->used();
    }
    ctx->Unmap(big_.Get(), 0);
    ++writes;
    sent_ = true;
}

ID3D11Buffer* FrameConsts::small_one(ID3D11Device* dev, size_t bytes, To to, UINT slot) {
    ComPtr<ID3D11Buffer>& b = small_[static_cast<int>(to)][size_t{slot} << 20 | bytes];
    if (!b) {
        const D3D11_BUFFER_DESC bd{static_cast<UINT>(bytes), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        if (FAILED(dev->CreateBuffer(&bd, nullptr, &b))) return nullptr;
    }
    return b.Get();
}

void FrameConsts::bind(ID3D11Device* dev, ID3D11DeviceContext* ctx, To to, UINT slot, size_t room, uint32_t at, size_t bytes) {
    const size_t whole = std::min(ConstRoom::places(bytes), kMostBound);
    if (sent_) {
        const UINT first = static_cast<UINT>((first_[room] + at) / 16), n = static_cast<UINT>(whole / 16);
        if (to != To::Vs && to != To::VsMany) ctx1_->PSSetConstantBuffers1(slot, 1, big_.GetAddressOf(), &first, &n);
        if (to != To::Ps) ctx1_->VSSetConstantBuffers1(slot, 1, big_.GetAddressOf(), &first, &n);
        return;
    }
    size_t size = whole;
    if (to == To::VsMany)
        for (size = 1024; size < whole;) size *= 2;
    ID3D11Buffer* b = small_one(dev, size, to, slot);
    D3D11_MAPPED_SUBRESOURCE ms;
    if (!b || FAILED(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) return;
    std::memcpy(ms.pData, rooms_[room]->data() + at, whole);
    ctx->Unmap(b, 0);
    ++writes;
    if (to != To::Vs && to != To::VsMany) ctx->PSSetConstantBuffers(slot, 1, &b);
    if (to != To::Ps) ctx->VSSetConstantBuffers(slot, 1, &b);
}

} // namespace castlemist::render
