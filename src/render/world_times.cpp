/// @file
/// @brief What each part of WorldView's frame costs (world_times.h).

#include "world_times.h"

#include "detail/shader_compile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace castlemist::render {

using Microsoft::WRL::ComPtr;

void WorldTimes::begin(ID3D11Device* dev, ID3D11DeviceContext* ctx, const WorldDrawCounts* counts, const char* name) {
    if (!on_) return;
    dev_ = dev;
    ctx_ = ctx;
    counts_ = counts;
    used_ = 0;
    const D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    if (!steady_ && FAILED(dev->CreateQuery(&d, &steady_))) {
        ctx_ = nullptr;
        return;
    }
    ctx->Begin(steady_.Get());
    next(name);
}

void WorldTimes::next(const char* name) {
    if (used_ > 0 && slots_[used_ - 1].stats) ctx_->End(slots_[used_ - 1].stats.Get());
    if (used_ == slots_.size()) {
        Slot s;
        const D3D11_QUERY_DESC t{D3D11_QUERY_TIMESTAMP, 0}, p{D3D11_QUERY_PIPELINE_STATISTICS, 0};
        if (FAILED(dev_->CreateQuery(&t, &s.stamp)) || FAILED(dev_->CreateQuery(&p, &s.stats))) return;
        slots_.push_back(std::move(s));
    }
    Slot& s = slots_[used_++];
    s.name = name;
    s.counts = counts_ ? *counts_ : WorldDrawCounts{};
    ctx_->End(s.stamp.Get());
    ctx_->Begin(s.stats.Get());
    s.at = std::chrono::steady_clock::now();
}

void WorldTimes::end() {
    if (!on_ || !ctx_) return;
    next("");
    ctx_->End(slots_[used_ - 1].stats.Get());
    ctx_->End(steady_.Get());
}

std::vector<WorldTimes::Part> WorldTimes::read() {
    std::vector<Part> out;
    if (!on_ || !ctx_ || used_ < 2) return out;
    const auto wait = [&](ID3D11Query* q, void* to, UINT size) {
        while (ctx_->GetData(q, to, size, 0) == S_FALSE) {
        }
    };
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
    wait(steady_.Get(), &dj, sizeof dj);
    std::vector<UINT64> at(used_);
    for (size_t i = 0; i < used_; ++i) wait(slots_[i].stamp.Get(), &at[i], sizeof at[i]);
    for (size_t i = 0; i + 1 < used_; ++i) {
        D3D11_QUERY_DATA_PIPELINE_STATISTICS st{};
        wait(slots_[i].stats.Get(), &st, sizeof st);
        const std::string name = slots_[i].name;
        auto p = std::find_if(out.begin(), out.end(), [&](const Part& x) { return x.name == name; });
        if (p == out.end()) p = out.insert(out.end(), Part{slots_[i].name, 0, 0, 0, 0, {}});
        p->cpuMs += std::chrono::duration<float, std::milli>(slots_[i + 1].at - slots_[i].at).count();
        p->gpuMs += static_cast<float>(static_cast<double>(at[i + 1] - at[i]) * 1000.0 / static_cast<double>(std::max<UINT64>(1, dj.Frequency)));
        p->triangles += st.IAPrimitives;
        p->pixels += st.PSInvocations;
        const WorldDrawCounts c = slots_[i + 1].counts - slots_[i].counts;
        p->counts.draws += c.draws, p->counts.writes += c.writes, p->counts.binds += c.binds;
    }
    if (dj.Disjoint) out.clear();
    return out;
}

namespace {
constexpr UINT kBallastSide = 2048;
constexpr const char* kBallast = R"(
float4 VSMain(uint id : SV_VertexID) : SV_Position {
    float2 t = float2((id << 1) & 2, id & 2);
    return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);
}
float4 PSMain(float4 p : SV_Position) : SV_Target {
    float4 x = p.xyxy * 0.001;
    [loop] for (int i = 0; i < 400; ++i) x = frac(x * 1.37 + x.yzwx * 0.61 + 0.11);
    return x;
}
)";
}  // namespace

void WorldBallast::draw(ID3D11DeviceContext* ctx) {
    const D3D11_VIEWPORT vp{0, 0, kBallastSide, kBallastSide, 0, 1};
    ctx->OMSetRenderTargets(1, rtv_.GetAddressOf(), nullptr);
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    ctx->RSSetViewports(1, &vp);
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs_.Get(), nullptr, 0);
    ctx->PSSetShader(ps_.Get(), nullptr, 0);
    ctx->Draw(3, 0);
}

float WorldBallast::time_one(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    ComPtr<ID3D11Query> done;
    const D3D11_QUERY_DESC d{D3D11_QUERY_EVENT, 0};
    if (FAILED(dev->CreateQuery(&d, &done))) return 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 8; ++i) draw(ctx);
    ctx->End(done.Get());
    BOOL yes = FALSE;
    while (ctx->GetData(done.Get(), &yes, sizeof yes, 0) == S_FALSE) {
    }
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count() / 8;
}

bool WorldBallast::queue(ID3D11Device* dev, ID3D11DeviceContext* ctx, float ms) {
    if (!rtv_) {
        ComPtr<ID3DBlob> v, p;
        ComPtr<ID3D11Texture2D> t;
        D3D11_TEXTURE2D_DESC td{kBallastSide, kBallastSide, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        if (FAILED(compile_shader(kBallast, "VSMain", "vs_5_0", &v)) || FAILED(compile_shader(kBallast, "PSMain", "ps_5_0", &p)) ||
            FAILED(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs_)) ||
            FAILED(dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps_)) ||
            FAILED(dev->CreateTexture2D(&td, nullptr, &t)) || FAILED(dev->CreateRenderTargetView(t.Get(), nullptr, &rtv_)))
            return false;
        time_one(dev, ctx);
        oneMs_ = std::max(0.05f, time_one(dev, ctx));
    }
    const int n = std::clamp(static_cast<int>(std::ceil(ms / oneMs_)), 1, 4000);
    for (int i = 0; i < n; ++i) draw(ctx);
    ctx->Flush();
    return true;
}

std::string world_times_table(const std::vector<std::vector<WorldTimes::Part>>& frames,
                              const std::vector<std::vector<WorldTimes::Part>>& busy, uint64_t screenPixels) {
    std::vector<WorldTimes::Part> names;
    for (const auto* set : {&frames, &busy})
        for (const auto& f : *set)
            for (const WorldTimes::Part& p : f)
                if (std::none_of(names.begin(), names.end(), [&](const WorldTimes::Part& x) { return std::string(x.name) == p.name; })) names.push_back(p);
    const auto middle = [](const std::vector<std::vector<WorldTimes::Part>>& set, const std::string& name, float WorldTimes::Part::*what) {
        std::vector<float> v;
        for (const auto& f : set) {
            float x = 0;
            for (const WorldTimes::Part& p : f)
                if (name.empty() || name == p.name) x += p.*what;
            v.push_back(x);
        }
        if (v.empty()) return 0.0f;
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    char line[256];
    std::string out = "part            cpu_ms gpu_seen_ms gpu_work_ms   draws  writes   binds  ktris  screens\n";
    const auto row = [&](const char* name, const std::string& key, const WorldTimes::Part& p) {
        std::snprintf(line, sizeof line, "%-15s %6.2f %11.2f %11.2f %7u %7u %7u %6llu %8.2f\n", name, middle(frames, key, &WorldTimes::Part::cpuMs),
                      middle(frames, key, &WorldTimes::Part::gpuMs), middle(busy, key, &WorldTimes::Part::gpuMs), p.counts.draws, p.counts.writes,
                      p.counts.binds, static_cast<unsigned long long>(p.triangles / 1000),
                      static_cast<double>(p.pixels) / static_cast<double>(std::max<uint64_t>(1, screenPixels)));
        out += line;
    };
    WorldTimes::Part all;
    for (const WorldTimes::Part& p : names) {
        row(p.name, p.name, p);
        all.triangles += p.triangles, all.pixels += p.pixels;
        all.counts.draws += p.counts.draws, all.counts.writes += p.counts.writes, all.counts.binds += p.counts.binds;
    }
    row("all", "", all);
    return out;
}

} // namespace castlemist::render
