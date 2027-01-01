/// @file
/// @brief The mirror pictures of a map (world_mirror.h).

#include "world_mirror.h"
#include "world_filter.h"

#include <emmintrin.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>
#include <utility>

namespace castlemist::render {

using Extractor = castlemist::model::Extractor;

namespace {

/// The game sorts the points into squares of this size, and looks this far around the camera.
constexpr float kSquare = 9216.0f, kReach = 10000.0f;
/// Pairs kept in memory: 8 MB.
constexpr size_t kKept = 32;
/// A camera that moves this far from one frame to the next was put there: the picture changes at once, as it does when a
/// player arrives. The distance is this program's choice.
constexpr float kJump = 10000.0f;

int square(float v) { return static_cast<int>(v / kSquare); }   // towards 0, as the client

uint32_t dword(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}

float apart2(const float a[3], const float b[3]) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}

} // namespace

MirrorPicture read_mirror_picture(const std::vector<uint8_t>& dds, std::string& why) {
    constexpr size_t kHeader = 128;
    if (dds.size() < kHeader || std::memcmp(dds.data(), "DDS ", 4) != 0) return why = "not a DDS file", MirrorPicture{};
    if (!(dword(dds, 112) & 0x200)) return why = "not a picture with six sides", MirrorPicture{};
    const uint32_t masks[4] = {dword(dds, 92), dword(dds, 96), dword(dds, 100), dword(dds, 104)};
    if ((dword(dds, 80) & 4) || dword(dds, 88) != 32 || masks[0] != 0xFF0000 || masks[1] != 0xFF00 || masks[2] != 0xFF || masks[3] != 0xFF000000)
        return why = "another color format", MirrorPicture{};
    if (dword(dds, 12) != static_cast<uint32_t>(kMirrorSide) || dword(dds, 16) != static_cast<uint32_t>(kMirrorSide))
        return why = "another size", MirrorPicture{};
    const uint32_t stored = std::max(1u, dword(dds, 28));
    const int levels = static_cast<int>(std::min<uint32_t>(stored, kMirrorLevels));
    size_t side = 0;   // all the sizes the file has of one side
    for (uint32_t l = 0; l < std::min(stored, 7u); ++l) side += static_cast<size_t>(kMirrorSide >> l) * static_cast<size_t>(kMirrorSide >> l) * 4;
    if (dds.size() < kHeader + 6 * side) return why = "cut short", MirrorPicture{};

    MirrorPicture out(kMirrorBytes);
    for (size_t f = 0; f < 6; ++f) {
        uint8_t* to = out.data() + f * (kMirrorBytes / 6);
        std::memcpy(to, dds.data() + kHeader + f * side, mirror_level_offset(levels));
        for (int l = levels; l < kMirrorLevels; ++l) {
            const uint8_t* big = to + mirror_level_offset(l - 1);
            uint8_t* small = to + mirror_level_offset(l);
            const size_t n = static_cast<size_t>(kMirrorSide >> l), row = n * 2 * 4;
            for (size_t y = 0; y < n; ++y)
                for (size_t x = 0; x < n; ++x)
                    for (size_t c = 0; c < 4; ++c) {
                        const uint8_t* p = big + 2 * y * row + 2 * x * 4 + c;
                        small[(y * n + x) * 4 + c] = static_cast<uint8_t>((p[0] + p[4] + p[row] + p[row + 4] + 2) / 4);
                    }
        }
    }
    return out;
}

uint64_t mirror_zone(const Extractor::MapSky& sky, const float p[3]) {
    uint64_t best = 0;
    float most = 0;
    for (const EnvPart& part : env_parts(sky, p)) {   // the zones that count; their weights there are shares of each other
        if (!part.zone) continue;
        const float w = env_zone_weight(*part.zone, p);
        if (w >= 0.5f && (best == 0 || w > most)) best = part.zone->guid, most = w;
    }
    return best;
}

int mirror_point(const std::vector<Extractor::MapCubeMaps::Sample>& points, const float eye[3], uint64_t zone) {
    const int x0 = square(eye[0] - kReach), x1 = square(eye[0] + kReach), y0 = square(eye[1] - kReach), y1 = square(eye[1] + kReach);
    const auto near_by = [&](const float p[3]) {
        const int x = square(p[0]), y = square(p[1]);
        return x >= x0 && x <= x1 && y >= y0 && y <= y1;
    };
    // The squares count every point, also those that cannot be used.
    const bool all = std::none_of(points.begin(), points.end(), [&](const auto& s) { return near_by(s.position); });
    int best = -1;
    bool own = false;
    float least = std::numeric_limits<float>::max();
    for (size_t i = 0; i < points.size(); ++i) {
        const auto& s = points[i];
        if (!s.dayDefault || !s.nightDefault || (!all && !near_by(s.position))) continue;
        const bool mine = s.envId != 0 && s.envId == zone;
        if (!mine && (s.envId != 0 || own)) continue;
        const float d = apart2(s.position, eye);
        if ((mine && !own) || d < least) best = static_cast<int>(i), least = d;
        own = own || mine;
    }
    return best;
}

void mix_mirror(const MirrorPair& from, const MirrorPair& to, float left, float day, MirrorPicture& out) {
    left = std::clamp(left, 0.0f, 1.0f);
    day = std::clamp(day, 0.0f, 1.0f);
    struct Part { const MirrorPicture* p; float w; };
    Part parts[4] = {{&to.day, (1 - left) * day}, {&to.night, (1 - left) * (1 - day)}, {&from.day, left * day}, {&from.night, left * (1 - day)}};
    const auto end = std::remove_if(std::begin(parts), std::end(parts), [](const Part& q) { return !(q.w > 0) || q.p->size() != kMirrorBytes; });
    const size_t n = static_cast<size_t>(end - parts);
    if (n == 0) {
        out.assign(kMirrorBytes, 0);
        return;
    }
    out.resize(kMirrorBytes);
    if (n == 1) {
        out = *parts[0].p;
        return;
    }
    // Whole numbers of 1/32768: a color that all parts share stays as it is.
    int w[4] = {};
    int rest = 32768;
    for (size_t k = 1; k < n; ++k) rest -= w[k] = std::min(rest, static_cast<int>(parts[k].w * 32768.0f + 0.5f));
    w[0] = rest;
    for (size_t k = 0; k < n; ++k)
        if (w[k] == 32768) {   // the others are too small to count, and this does not fit the multiplication below
            out = *parts[k].p;
            return;
        }
    const uint8_t* p[4] = {};
    for (size_t k = 0; k < 4; ++k) p[k] = parts[k < n ? k : 0].p->data();
    // This runs in every frame of a change, so 16 bytes at a time.
    static_assert(kMirrorBytes % 16 == 0);
    const __m128i zero = _mm_setzero_si128(), w01 = _mm_set1_epi32(w[0] | w[1] << 16), w23 = _mm_set1_epi32(w[2] | w[3] << 16);
    for (size_t i = 0; i < kMirrorBytes; i += 16) {
        const auto load = [&](size_t k) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p[k] + i)); };
        const __m128i a = load(0), b = load(1), c = load(2), d = load(3);
        const __m128i ab0 = _mm_unpacklo_epi8(a, b), ab1 = _mm_unpackhi_epi8(a, b), cd0 = _mm_unpacklo_epi8(c, d), cd1 = _mm_unpackhi_epi8(c, d);
        const auto four = [&](__m128i ab, __m128i cd) { return _mm_srli_epi32(_mm_add_epi32(_mm_madd_epi16(ab, w01), _mm_madd_epi16(cd, w23)), 15); };
        const __m128i lo = _mm_packs_epi32(four(_mm_unpacklo_epi8(ab0, zero), _mm_unpacklo_epi8(cd0, zero)), four(_mm_unpackhi_epi8(ab0, zero), _mm_unpackhi_epi8(cd0, zero)));
        const __m128i hi = _mm_packs_epi32(four(_mm_unpacklo_epi8(ab1, zero), _mm_unpacklo_epi8(cd1, zero)), four(_mm_unpackhi_epi8(ab1, zero), _mm_unpackhi_epi8(cd1, zero)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out.data() + i), _mm_packus_epi16(lo, hi));
    }
}

void MirrorChange::step(int want, float seconds) {
    if (from < 0) {
        from = want;
        return;
    }
    if (to >= 0 && (left -= std::max(0.0f, seconds)) <= 0) from = std::exchange(to, -1), left = 0;
    if (to < 0 && want >= 0 && want != from) to = want, left = kMirrorFade;
}

struct WorldMirror::Job {
    int point = -1;
    uint32_t day = 0, night = 0;
    std::mutex m;
    bool done = false;
    std::shared_ptr<const MirrorPair> pair;   ///< null when done: it could not be read
};

void WorldMirror::set(const Extractor::MapCubeMaps& maps) {
    using Sample = Extractor::MapCubeMaps::Sample;
    const auto same = [](const Sample& a, const Sample& b) {
        return a.dayDefault == b.dayDefault && a.nightDefault == b.nightDefault && a.envId == b.envId && std::equal(a.position, a.position + 3, b.position);
    };
    tex_.Reset();   // the device can be another one
    srv_.Reset();
    made_ = nullptr;
    drawn_ = {-1, -1, -1, -1};
    if (std::equal(points_.begin(), points_.end(), maps.samples.begin(), maps.samples.end(), same)) return;
    points_ = maps.samples;
    usable_ = static_cast<int>(std::count_if(points_.begin(), points_.end(), [](const Sample& s) { return s.dayDefault && s.nightDefault; }));
    reading_.reset();   // a thread still reading keeps its own
    kept_.clear();
    change_ = {};
    last_ = -1;
}

void WorldMirror::take_job() {
    if (!reading_) return;
    std::shared_ptr<const MirrorPair> pair;
    {
        std::lock_guard<std::mutex> lock(reading_->m);
        if (!reading_->done) return;
        pair = reading_->pair;
    }
    const size_t i = static_cast<size_t>(std::exchange(reading_, nullptr)->point);
    if (pair) {
        kept_[static_cast<int>(i)] = {std::move(pair), frames_};
    } else {   // as a point without pictures: the next one is used
        points_[i].dayDefault = points_[i].nightDefault = 0;
        --usable_;
    }
    while (kept_.size() > kKept) {
        auto oldest = kept_.end();
        for (auto it = kept_.begin(); it != kept_.end(); ++it)
            if (it->first != change_.from && it->first != change_.to && (oldest == kept_.end() || it->second.used < oldest->second.used)) oldest = it;
        if (oldest == kept_.end()) break;
        kept_.erase(oldest);
    }
}

std::shared_ptr<WorldMirror::Job> WorldMirror::job_of(int point) const {
    auto job = std::make_shared<Job>();
    job->point = point;
    job->day = points_[static_cast<size_t>(point)].dayDefault;
    job->night = points_[static_cast<size_t>(point)].nightDefault;
    return job;
}

void WorldMirror::start_job(int point) {
    std::shared_ptr<Job> job = reading_ = job_of(point);
    std::thread([job, read = read_] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        read_pair(*job, read);
    }).detach();
}

void WorldMirror::read_pair(Job& job, const Read& read) {
    auto pair = std::make_shared<MirrorPair>();
    for (const auto& [file, to] : {std::pair<uint32_t, MirrorPicture*>{job.day, &pair->day}, {job.night, &pair->night}}) {
        std::string why;
        try {
            *to = read_mirror_picture(read(file), why);
        } catch (const std::exception& e) {
            why = e.what();
        }
        if (to->empty()) std::fprintf(stderr, "[map] mirror picture %u: %s\n", file, why.c_str());
    }
    std::lock_guard<std::mutex> lock(job.m);
    if (!pair->day.empty() && !pair->night.empty()) job.pair = std::move(pair);
    job.done = true;
}

void WorldMirror::settle(const Extractor::MapSky& sky, const float eye[3]) {
    if (!read_) return;
    reading_.reset();
    for (int want; (want = mirror_point(points_, eye, mirror_zone(sky, eye))) >= 0;) {
        if (kept_.contains(want)) {
            change_ = {.from = want};
            std::copy_n(eye, 3, eye_);
            return;
        }
        reading_ = job_of(want);
        read_pair(*reading_, read_);
        take_job();   // one that cannot be read does not count from here on
    }
}

bool WorldMirror::upload(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
    if (made_ != dev) {
        made_ = dev;
        tex_.Reset();
        srv_.Reset();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = td.Height = static_cast<UINT>(kMirrorSide);
        td.MipLevels = static_cast<UINT>(kMirrorLevels);
        td.ArraySize = 6;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
        if (FAILED(dev->CreateTexture2D(&td, nullptr, &tex_)) || FAILED(dev->CreateShaderResourceView(tex_.Get(), nullptr, &srv_))) srv_.Reset();
    }
    if (!srv_) return false;
    for (int f = 0; f < 6; ++f)
        for (int l = 0; l < kMirrorLevels; ++l)
            ctx->UpdateSubresource(tex_.Get(), D3D11CalcSubresource(static_cast<UINT>(l), static_cast<UINT>(f), static_cast<UINT>(kMirrorLevels)), nullptr,
                                   mixed_.data() + static_cast<size_t>(f) * (kMirrorBytes / 6) + mirror_level_offset(l),
                                   static_cast<UINT>(kMirrorSide >> l) * 4, 0);
    return true;
}

ID3D11ShaderResourceView* WorldMirror::frame(ID3D11Device* dev, ID3D11DeviceContext* ctx, const Extractor::MapSky& sky, const float eye[3],
                                             float day, double now) {
    if (!read_ || usable_ == 0) return nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    ++frames_;
    take_job();
    const int want = mirror_point(points_, eye, mirror_zone(sky, eye));
    if (want < 0) return nullptr;
    const float seconds = last_ < 0 ? 0.0f : apart2(eye, eye_) > kJump * kJump ? 2 * kMirrorFade : static_cast<float>(now - last_);
    const auto it = kept_.find(want);
    if (it != kept_.end()) {
        it->second.used = frames_;
        if (seconds > kMirrorFade) change_ = {};
        change_.step(want, seconds);
        std::copy_n(eye, 3, eye_);
        last_ = now;
    } else if (!reading_) {   // until it is there the picture stays as it is, and the clock waits
        start_job(want);
    }
    if (change_.from < 0) return nullptr;
    const std::array<float, 4> is = {static_cast<float>(change_.from), static_cast<float>(change_.to), change_.share(), day};
    if (is != drawn_ || made_ != dev) {
        const MirrorPair& from = *kept_[change_.from].pair;
        mix_mirror(from, change_.to < 0 ? from : *kept_[change_.to].pair, change_.share(), day, mixed_);
        if (!upload(dev, ctx)) return nullptr;
        drawn_ = is;
    }
    ms_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return srv_.Get();
}

} // namespace castlemist::render
