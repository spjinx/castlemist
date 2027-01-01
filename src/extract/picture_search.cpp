/// @file
/// @brief Search by picture (castlemist/extract/picture_search.h): the comparison.
///
/// A texture c is compared with the picture q as q = g * c: one brightness g for the whole picture,
/// within kDarkest and kBrightest. One with see-through parts is also compared as q = g * p + b * e,
/// where p is what it adds, e how much of the background is seen and b the background's colour, which
/// nobody knows. Both have one best g (and b), found from a few sums.
///
/// First every texture is compared roughly, four times: whole, the picture's inner part (a crop with
/// a margin around it), and its lower and its upper half (something covers the other). The best of
/// each go on. For those the crop is moved and sized a little, and the worst half of the cells is
/// left out of the sum: a frame, a number in the corner, a cut-off edge.

#include "castlemist/extract/picture_search.h"

#include <emmintrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <system_error>
#include <thread>

namespace castlemist::extract {
namespace {

constexpr int N = kPrintCells, S = kPrintSide;
constexpr float kDarkest = 0.45f, kBrightest = 1.25f;
constexpr int kKeptCells = N / 2;            // of the fine comparison
constexpr float kWholeShare = 0.25f;         // how much the left-out cells still count
constexpr float kWholeMost = 40.0f;
constexpr float kOneColour = 2.0f;           // the widest channel's spread, 0 to 255
constexpr uint8_t kClear = 8;                // alpha below this: nothing is there
constexpr double kClearShare = 0.05;         // of the picture, to be one with see-through parts
// What is left between the two, as a share of the picture's own contrast.
constexpr float kSameLeft = 0.03f, kSureLeft = 0.12f, kLikeLeft = 0.30f;
constexpr float kLikeWhole = 0.60f;          // the same without the edge, where a frame is: a like one is not like in one half only
constexpr float kNearly = 2.0f;              // this near it is like it, however little there is to see
constexpr ptrdiff_t kMostSure = 6;           // more "sure" ones than this: it is a simple shape many textures have
constexpr float kClearly = 0.4f;             // then the first is it only when it is this much nearer than the next

using Weights = std::array<int16_t, N>;

// ---------------------------------------------------------------- the grid --

// The mean of @p ch channels over a grid of S x S laid over the box (x0, y0, x1, y1), in pixels. What
// lies outside the picture is as its edge.
template <int ch>
void grid(const uint8_t* px, int w, int h, double x0, double y0, double x1, double y1, double* out) {
    const double wide = (x1 - x0) / S, high = (y1 - y0) / S;
    std::fill(out, out + ch * N, 0.0);
    std::array<double, S> area{};
    const int top = static_cast<int>(std::floor(y0)), bottom = static_cast<int>(std::ceil(y1));
    std::array<double, ch * S> line{};
    for (int y = top; y < bottom; ++y) {
        const uint8_t* row = px + static_cast<size_t>(std::clamp(y, 0, h - 1)) * static_cast<size_t>(w) * ch;
        // This row of pixels in each column of the grid.
        for (int gx = 0; gx < S; ++gx) {
            const double a = x0 + gx * wide, b = a + wide;
            const int first = static_cast<int>(std::floor(a)), last = static_cast<int>(std::ceil(b)) - 1;
            double sum[ch] = {}, all = 0;
            const auto part = [&](int x, double share) {
                const uint8_t* p = row + static_cast<size_t>(std::clamp(x, 0, w - 1)) * ch;
                for (int c = 0; c < ch; ++c) sum[c] += share * p[c];
                all += share;
            };
            if (first >= last) {
                part(first, 1);
            } else {
                part(first, first + 1 - a);
                part(last, b - last);
                const int from = std::max(first + 1, 0), to = std::min(last, w);
                uint32_t whole[ch] = {};
                for (int x = from; x < to; ++x)
                    for (int c = 0; c < ch; ++c) whole[c] += row[static_cast<size_t>(x) * ch + c];
                if (to > from) {
                    for (int c = 0; c < ch; ++c) sum[c] += whole[c];
                    all += to - from;
                }
            }
            for (int c = 0; c < ch; ++c) line[gx * ch + c] = sum[c] / std::max(all, 1e-9);
        }
        const int begin = std::clamp(static_cast<int>((y - y0) / high), 0, S - 1);
        for (int gy = begin; gy < S && y0 + gy * high < y + 1; ++gy) {
            const double share = std::min<double>(y + 1, y0 + (gy + 1) * high) - std::max<double>(y, y0 + gy * high);
            if (share <= 0) continue;
            area[gy] += share;
            for (int gx = 0; gx < S; ++gx)
                for (int c = 0; c < ch; ++c) out[c * N + gy * S + gx] += share * line[gx * ch + c];
        }
    }
    for (int gy = 0; gy < S; ++gy)
        for (int c = 0; c < ch; ++c)
            for (int gx = 0; gx < S; ++gx) out[c * N + gy * S + gx] /= std::max(area[gy], 1e-9);
}

uint8_t rounded(double v) { return static_cast<uint8_t>(std::clamp(v + 0.5, 0.0, 255.0)); }

// ------------------------------------------------------------ rough: all --

int32_t total(__m128i sum) {
    sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8));
    return _mm_cvtsi128_si32(_mm_add_epi32(sum, _mm_srli_si128(sum, 4)));
}
__m128i load(const void* p) { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }

// The sum of a * b over n (a multiple of 16) places.
int32_t dot(const uint8_t* a, const int16_t* b, int n) {
    const __m128i zero = _mm_setzero_si128();
    __m128i sum = zero;
    for (int i = 0; i < n; i += 16) {
        const __m128i v = load(a + i);
        sum = _mm_add_epi32(sum, _mm_madd_epi16(_mm_unpacklo_epi8(v, zero), load(b + i)));
        sum = _mm_add_epi32(sum, _mm_madd_epi16(_mm_unpackhi_epi8(v, zero), load(b + i + 8)));
    }
    return total(sum);
}

// The sum of w * a * b over the cells.
int32_t dot(const uint8_t* a, const uint8_t* b, const Weights& w) {
    const __m128i zero = _mm_setzero_si128();
    __m128i sum = zero;
    for (int i = 0; i < N; i += 16) {
        const __m128i va = load(a + i), vb = load(b + i);
        const __m128i low = _mm_mullo_epi16(_mm_unpacklo_epi8(va, zero), load(w.data() + i));
        const __m128i high = _mm_mullo_epi16(_mm_unpackhi_epi8(va, zero), load(w.data() + i + 8));
        sum = _mm_add_epi32(sum, _mm_madd_epi16(low, _mm_unpacklo_epi8(vb, zero)));
        sum = _mm_add_epi32(sum, _mm_madd_epi16(high, _mm_unpackhi_epi8(vb, zero)));
    }
    return total(sum);
}

double brightness(double qc, double cc) { return cc > 1e-3 ? std::clamp(qc / cc, double{kDarkest}, double{kBrightest}) : 1.0; }

// The picture through one window and one set of weights.
struct Rough {
    std::array<int16_t, kPrintColours> wq{};
    Weights w{};
    double qq = 0, weight = 0;

    Rough(const std::array<uint8_t, kPrintColours>& q, const Weights& weights) : w(weights) {
        for (int k = 0; k < 3; ++k)
            for (int i = 0; i < N; ++i) {
                wq[k * N + i] = static_cast<int16_t>(q[k * N + i] * w[i]);
                qq += double(wq[k * N + i]) * q[k * N + i];
            }
        for (int16_t v : w) weight += 3 * v;
    }

    // The mean square of what is left between the picture and a texture. @p see: null, or its see-through parts.
    float operator()(const uint8_t* c, const uint8_t* see) const {
        double cc = 0;
        for (int k = 0; k < 3; ++k) cc += dot(c + k * N, c + k * N, w);
        const double qc = dot(c, wq.data(), kPrintColours);
        double g = brightness(qc, cc);
        double best = qq - 2 * g * qc + g * g * cc;
        if (see) {
            const uint8_t* e = see + kPrintColours;
            const double ee = dot(e, e, w);
            double qp = 0, pp = 0, known = qq;
            for (int k = 0; k < 3; ++k) {
                const uint8_t* p = see + k * N;
                const double pe = dot(p, e, w), qe = dot(e, wq.data() + k * N, N);
                qp += dot(p, wq.data() + k * N, N) - (ee > 0 ? qe * pe / ee : 0);
                pp += dot(p, p, w) - (ee > 0 ? pe * pe / ee : 0);
                known -= ee > 0 ? qe * qe / ee : 0;
            }
            g = brightness(qp, pp);
            best = std::min(best, known - 2 * g * qp + g * g * pp);
        }
        return static_cast<float>(std::max(best, 0.0) / weight);
    }
};

// ------------------------------------------------------ fine: a short list --

struct Apart {
    float distance = INFINITY;   // over the cells that agree best, and a little of the rest
    float left = 1;              // of the picture's contrast: 0 all of it is explained, 1 nothing
    float whole = 1;             // the same over every cell but the edge, not only the ones that agree best
    bool operator<(const Apart& o) const { return distance < o.distance; }
};

// Not at the edge.
constexpr std::array<uint8_t, N> kInner = [] {
    std::array<uint8_t, N> in{};
    for (int i = 0; i < N; ++i) in[i] = i >= S && i < N - S && i % S && i % S != S - 1;
    return in;
}();

struct Fine {
    std::array<float, N> e{}, sorted{};
    std::array<uint8_t, N> on{};

    Apart operator()(const float* q, const uint8_t* c, const uint8_t* see) {
        const Apart plain = one(q, c, nullptr);
        return see ? std::min(plain, one(q, see, see + kPrintColours)) : plain;
    }

private:
    // What is left in the cells that count (on), as a share of what there is to see in them. The background proves
    // nothing: it is what makes the two agree. Only a sign of one colour is known by its shape before it, which
    // proves less.
    float left(const float* q, const uint8_t* empty) const {
        std::array<uint8_t, N> there = on;
        for (int i = 0; i < N; ++i) there[i] = on[i] && (!empty || empty[i] < 128);
        const float of = left_in(q, there);
        return of >= 0 ? std::min(of, 1.0f) : empty ? std::min(2 * std::abs(left_in(q, on)), 1.0f) : 1;
    }

    // -1 where there is too little to see.
    float left_in(const float* q, const std::array<uint8_t, N>& of) const {
        constexpr float kLeast = 2;
        float n = 0, apart = 0, sum = 0;
        for (int i = 0; i < N; ++i)
            if (of[i]) n += 1, apart += e[i];
        if (n < N / 8) return -1;
        for (int k = 0; k < 3; ++k) {
            float mean = 0, squares = 0;
            for (int i = 0; i < N; ++i) {
                if (!of[i]) continue;
                mean += q[k * N + i];
                squares += q[k * N + i] * q[k * N + i];
            }
            sum += squares - mean * mean / n;
        }
        const float contrast = std::sqrt(std::max(0.0f, sum / (3 * n)));
        return contrast < kLeast ? -1 : std::sqrt(apart / (3 * n)) / contrast;
    }

    Apart one(const float* q, const uint8_t* c, const uint8_t* empty) {
        on.fill(1);
        float whole = 0, kept = 0, least = 1, all = 1;
        for (int turn = 0; turn < 3; ++turn) {
            float qc = 0, cc = 0, ee = 0, qe[3] = {}, ce[3] = {}, b[3] = {};
            if (empty)
                for (int i = 0; i < N; ++i)
                    if (on[i]) ee += float(empty[i]) * empty[i];
            for (int k = 0; k < 3; ++k) {
                for (int i = 0; i < N; ++i) {
                    if (!on[i]) continue;
                    const float cv = c[k * N + i], qv = q[k * N + i];
                    qc += qv * cv;
                    cc += cv * cv;
                    if (!empty) continue;
                    qe[k] += qv * empty[i];
                    ce[k] += cv * empty[i];
                }
                if (ee > 0) {
                    qc -= qe[k] * ce[k] / ee;
                    cc -= ce[k] * ce[k] / ee;
                }
            }
            const float g = static_cast<float>(brightness(qc, cc));
            // A background is a colour: 0 to 255 where all of it is seen (empty = 255).
            for (int k = 0; k < 3 && ee > 0; ++k) b[k] = std::clamp((qe[k] - g * ce[k]) / ee, 0.0f, 1.0f);
            for (int i = 0; i < N; ++i) {
                e[i] = 0;
                for (int k = 0; k < 3; ++k) {
                    const float d = q[k * N + i] - g * c[k * N + i] - (empty ? b[k] * empty[i] : 0);
                    e[i] += d * d;
                }
            }
            sorted = e;
            std::nth_element(sorted.begin(), sorted.begin() + kKeptCells - 1, sorted.end());
            const float limit = sorted[kKeptCells - 1];
            kept = std::accumulate(sorted.begin(), sorted.begin() + kKeptCells, 0.0f);
            if (!turn) {
                whole = std::accumulate(e.begin(), e.end(), 0.0f);
                least = left(q, empty);
                all = std::abs(left_in(q, kInner));
            }
            for (int i = 0; i < N; ++i) on[i] = e[i] <= limit;
        }
        kept = std::sqrt(kept / (3 * kKeptCells));
        whole = std::sqrt(whole / (3 * N));
        return {kept + kWholeShare * std::min(kWholeMost, whole), std::min(least, left(q, empty)), all};
    }
};

// ------------------------------------------------------------- the picture --

// The picture over one background, seen through a window laid a little off.
struct Seen {
    std::vector<uint8_t> px;   // RGB
    int w = 0, h = 0;

    void through(double x, double y, double bigger, std::array<double, kPrintColours>& out) const {
        grid<3>(px.data(), w, h, (x - bigger / 2) * w, (y - bigger / 2) * h, (1 + x + bigger / 2) * w, (1 + y + bigger / 2) * h, out.data());
    }
};

std::array<uint8_t, kPrintColours> bytes_of(const std::array<double, kPrintColours>& v) {
    std::array<uint8_t, kPrintColours> out;
    for (size_t i = 0; i < v.size(); ++i) out[i] = rounded(v[i]);
    return out;
}

// The picture smaller, so that every window over it is quick. Never larger than it is.
PicturePixels at_most(const img::PictureView& p, int side) {
    const int longer = std::max(p.width, p.height);
    PicturePixels out;
    out.width = longer <= side ? p.width : std::max(1, static_cast<int>(int64_t{p.width} * side / longer));
    out.height = longer <= side ? p.height : std::max(1, static_cast<int>(int64_t{p.height} * side / longer));
    out.rgba.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 4);
    const auto from = [](int i, int n, int all) { return static_cast<int>(int64_t{i} * all / n); };
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            const int x0 = from(x, out.width, p.width), x1 = std::max(x0 + 1, from(x + 1, out.width, p.width));
            const int y0 = from(y, out.height, p.height), y1 = std::max(y0 + 1, from(y + 1, out.height, p.height));
            uint64_t sum[4] = {};
            for (int sy = y0; sy < y1; ++sy)
                for (int sx = x0; sx < x1; ++sx) {
                    const uint8_t* s = p.rgba + (static_cast<size_t>(sy) * static_cast<size_t>(p.width) + static_cast<size_t>(sx)) * 4;
                    for (int c = 0; c < 4; ++c) sum[c] += s[c];
                }
            const uint64_t n = uint64_t(x1 - x0) * uint64_t(y1 - y0);
            uint8_t* to = &out.rgba[(static_cast<size_t>(y) * static_cast<size_t>(out.width) + static_cast<size_t>(x)) * 4];
            for (int c = 0; c < 4; ++c) to[c] = static_cast<uint8_t>((sum[c] + n / 2) / n);
        }
    return out;
}

// The picture itself; one that is see-through also over grey and over black.
std::vector<Seen> ways_to_see(const PicturePixels& p) {
    size_t clear = 0, gone = 0;
    const size_t n = p.rgba.size() / 4;
    for (size_t i = 3; i < p.rgba.size(); i += 4) {
        clear += p.rgba[i] < 250;
        gone += p.rgba[i] == 0;
    }
    const auto over = [&](int background) {
        Seen s{std::vector<uint8_t>(n * 3), p.width, p.height};
        for (size_t i = 0; i < n; ++i) {
            const int a = background < 0 ? 255 : p.rgba[i * 4 + 3];
            for (int c = 0; c < 3; ++c) s.px[i * 3 + c] = static_cast<uint8_t>((p.rgba[i * 4 + c] * a + std::max(background, 0) * (255 - a) + 127) / 255);
        }
        return s;
    };
    std::vector<Seen> out;
    out.push_back(over(-1));
    if (clear > n / 100 && gone < n) {   // see-through all over: its colours are the picture
        out.push_back(over(128));
        out.push_back(over(0));
    }
    return out;
}

// The spread of the widest channel.
double spread(std::span<const double> v) {
    double most = 0;
    for (size_t k = 0; k + N <= v.size(); k += N) {
        double sum = 0, squares = 0;
        for (int i = 0; i < N; ++i) {
            sum += v[k + i];
            squares += v[k + i] * v[k + i];
        }
        most = std::max(most, std::sqrt(std::max(0.0, squares / N - sum / N * (sum / N))));
    }
    return most;
}

template <class Of>
Weights weights_of(Of of) {
    Weights w{};
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) w[y * S + x] = static_cast<int16_t>(of(x, y));
    return w;
}

// Runs fn(first, last) over [0, n) on several threads; on this one when Windows gives none.
void share_out(size_t n, const std::function<void(size_t, size_t)>& fn) {
    const size_t threads = std::clamp<size_t>(std::thread::hardware_concurrency() / 2, 1, 8), part = n / threads + 1;
    std::vector<std::thread> pool;
    size_t at = 0;
    for (; at + part < n; at += part) {
        try {
            pool.emplace_back(fn, at, at + part);
        } catch (const std::system_error&) {
            break;
        }
    }
    fn(at, n);
    for (std::thread& t : pool) t.join();
}

// Whether two textures are the same picture, in another size or format.
bool same_picture(const PicturePrints& p, const PicturePrints::Row& a, const PicturePrints::Row& b) {
    constexpr int kMeanApart = 3, kMostApart = 16;   // more in one place is a mark, a number, another part
    if (int64_t{a.width} * b.height * 10 > int64_t{b.width} * a.height * 11 || int64_t{b.width} * a.height * 10 > int64_t{a.width} * b.height * 11)
        return false;
    const auto alike = [&](const uint8_t* x, const uint8_t* y, int n) {
        int sum = 0;
        for (int i = 0; i < n; ++i) {
            const int d = std::abs(x[i] - y[i]);
            if (d > kMostApart) return false;
            sum += d;
        }
        return sum <= kMeanApart * n;
    };
    const bool see_a = a.empty_at != p.kNone, see_b = b.empty_at != p.kNone;
    if (see_a != see_b) return false;
    constexpr int kSee = kPrintColours + kPrintCells;
    if (see_a) return alike(&p.see_through[size_t{a.empty_at} * kSee], &p.see_through[size_t{b.empty_at} * kSee], kSee);
    return alike(&p.colours[size_t{a.at} * kPrintColours], &p.colours[size_t{b.at} * kPrintColours], kPrintColours);
}

} // namespace

PicturePrint describe_picture(const img::PictureView& p) {
    PicturePrint out;
    if (p.width <= 0 || p.height <= 0 || !p.rgba) {
        out.one_colour = true;
        return out;
    }
    const size_t n = static_cast<size_t>(p.width) * static_cast<size_t>(p.height);
    std::array<double, 4 * N> plain;
    grid<4>(p.rgba, p.width, p.height, 0, 0, p.width, p.height, plain.data());
    for (int i = 0; i < kPrintColours; ++i) out.rgb[i] = rounded(plain[i]);
    out.one_colour = spread(std::span(plain).first(kPrintColours)) < kOneColour;
    size_t clear = 0;
    for (size_t i = 0; i < n; ++i) clear += p.rgba[i * 4 + 3] < kClear;
    // Empty all over: its colours are the picture.
    out.see_through = double(clear) > kClearShare * double(n) && clear < n;
    if (!out.see_through) return out;
    std::vector<uint8_t> adds(n * 3);
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) adds[i * 3 + c] = static_cast<uint8_t>((p.rgba[i * 4 + c] * p.rgba[i * 4 + 3] + 127) / 255);
    std::array<double, kPrintColours> over;
    grid<3>(adds.data(), p.width, p.height, 0, 0, p.width, p.height, over.data());
    out.over = bytes_of(over);
    for (int i = 0; i < N; ++i) out.empty[i] = rounded(255 - plain[3 * N + i]);
    // A white sign is known by its shape.
    if (out.one_colour) out.one_colour = spread(over) < kOneColour;
    return out;
}

PicturePixels crop_picture(const img::PictureView& p, const CropBox& box) {
    PicturePixels out;
    if (p.width <= 0 || p.height <= 0 || !p.rgba) return out;
    const auto edges = [](double a, double b, int n) {
        if (!(a <= b)) std::swap(a, b);   // also when one is no number
        const auto at = [n](double v) { return v >= 0 ? std::min(v, 1.0) * n : 0.0; };
        const int first = std::min(static_cast<int>(at(a) + 0.5), n - 1);
        return std::pair(first, std::clamp(static_cast<int>(at(b) + 0.5), first + 1, n));
    };
    const auto [x0, x1] = edges(box.x0, box.x1, p.width);
    const auto [y0, y1] = edges(box.y0, box.y1, p.height);
    out.width = x1 - x0;
    out.height = y1 - y0;
    const size_t line = static_cast<size_t>(out.width) * 4;
    out.rgba.resize(line * static_cast<size_t>(out.height));
    for (int y = 0; y < out.height; ++y)
        std::memcpy(&out.rgba[static_cast<size_t>(y) * line],
                    p.rgba + (static_cast<size_t>(y + y0) * static_cast<size_t>(p.width) + static_cast<size_t>(x0)) * 4, line);
    return out;
}

int alike_percent(bool sure, float distance) { return std::clamp(static_cast<int>(sure ? 100.5f - 0.9f * distance : 85.5f - 2 * distance), 0, 100); }

PictureAnswer find_picture(const PicturePrints& prints, const img::PictureView& picture, size_t most, const std::atomic<bool>* stop) {
    PictureAnswer out;
    std::vector<uint32_t> rows;
    rows.reserve(prints.ready());
    for (uint32_t i = 0; i < prints.rows.size(); ++i)
        if (prints.rows[i].state == PrintState::Ready) rows.push_back(i);
    if (rows.empty()) return out;
    out.compared = rows.size();
    if (describe_picture(picture).one_colour) {
        out.state = PictureAnswer::State::OneColour;
        return out;
    }
    const auto stopped = [&] { return stop && *stop; };
    const auto colours = [&](uint32_t row) { return &prints.colours[size_t{prints.rows[row].at} * kPrintColours]; };
    const auto see = [&](uint32_t row) -> const uint8_t* {
        const uint32_t at = prints.rows[row].empty_at;
        return at == PicturePrints::kNone ? nullptr : &prints.see_through[size_t{at} * (kPrintColours + kPrintCells)];
    };

    struct Pass {
        double inset;
        Weights w;
        size_t take;
    };
    const auto edge = [](int x, int y) { return !x || !y || x == S - 1 || y == S - 1; };
    const std::array<Pass, 4> passes{{
        {0, weights_of([&](int x, int y) { return edge(x, y) ? 1 : 5; }), 1000},
        {0.075, weights_of([&](int x, int y) { return edge(x, y) ? 1 : 5; }), 600},
        {0, weights_of([&](int x, int y) { return !edge(x, y) && y >= S / 2 - 1; }), 330},
        {0, weights_of([&](int x, int y) { return !edge(x, y) && y <= S / 2; }), 330},
    }};
    struct Window {
        double x, y, bigger;
    };
    std::vector<Window> windows{{0, 0, 0}};
    for (double bigger : {-0.16, -0.08, 0.0, 0.06})
        for (double x : {-0.05, -0.025, 0.0, 0.025, 0.05})
            for (double y : {-0.05, -0.025, 0.0, 0.025, 0.05})
                if ((x != 0 || y != 0 || bigger != 0) && (bigger < 0 || std::max(std::abs(x), std::abs(y)) < 0.03)) windows.push_back({x, y, bigger});
    constexpr size_t kWindowsKept = 3;

    std::vector<Apart> apart(prints.rows.size());
    std::vector<float> rough(rows.size());
    std::vector<uint32_t> order(rows.size());
    for (const Seen& seen : ways_to_see(at_most(picture, 128))) {
        std::array<double, kPrintColours> cells;
        seen.through(0, 0, 0, cells);
        if (spread(cells) < kOneColour) continue;   // a white sign has no colours without a background
        std::vector<uint32_t> list;
        for (const Pass& pass : passes) {
            if (stopped()) break;
            seen.through(0, 0, -2 * pass.inset, cells);
            const Rough compare(bytes_of(cells), pass.w);
            share_out(rows.size(), [&](size_t a, size_t b) {
                for (size_t i = a; i < b; ++i) rough[i] = compare(colours(rows[i]), see(rows[i]));
            });
            std::iota(order.begin(), order.end(), 0u);
            const size_t take = std::min(pass.take, order.size());
            std::nth_element(order.begin(), order.begin() + static_cast<ptrdiff_t>(take - 1), order.end(),
                             [&](uint32_t a, uint32_t b) { return rough[a] != rough[b] ? rough[a] < rough[b] : a < b; });
            for (size_t i = 0; i < take; ++i) list.push_back(rows[order[i]]);
        }
        if (stopped()) {
            out.state = PictureAnswer::State::Stopped;
            return out;
        }
        std::ranges::sort(list);
        list.erase(std::ranges::unique(list).begin(), list.end());

        std::vector<Rough> looks;
        std::vector<std::array<float, kPrintColours>> fine;
        for (const Window& w : windows) {
            seen.through(w.x, w.y, w.bigger, cells);
            looks.emplace_back(bytes_of(cells), passes[0].w);
            std::ranges::transform(cells, fine.emplace_back().begin(), [](double v) { return static_cast<float>(v); });
        }
        share_out(list.size(), [&](size_t a, size_t b) {
            Fine compare;
            std::vector<std::pair<float, size_t>> best(windows.size());
            for (size_t i = a; i < b; ++i) {
                const uint8_t *c = colours(list[i]), *s = see(list[i]);
                for (size_t w = 0; w < windows.size(); ++w) best[w] = {looks[w](c, s), w};
                std::partial_sort(best.begin(), best.begin() + kWindowsKept, best.end());
                Apart d = compare(fine[0].data(), c, s);
                for (size_t k = 0; k < kWindowsKept; ++k)
                    if (best[k].second) d = std::min(d, compare(fine[best[k].second].data(), c, s));
                apart[list[i]] = std::min(apart[list[i]], d);
            }
        });
    }

    // One that leaves next to nothing unexplained goes before another at half its distance.
    const auto order_of = [&](uint32_t row) { return apart[row].distance * (apart[row].left <= kSureLeft ? 0.5f : 1.0f); };
    const auto like = [](const Apart& a) {
        return a.distance <= kLikePicture && (a.left <= kSureLeft || (a.left <= kLikeLeft && a.whole <= kLikeWhole));
    };
    std::vector<PictureHit> hits;
    for (uint32_t row : rows)
        if (const Apart& a = apart[row]; a.distance <= kNearly || like(a)) hits.push_back({row, a.distance});
    std::ranges::stable_sort(hits, {}, [&](const PictureHit& h) { return order_of(h.row); });
    for (const PictureHit& h : hits) {
        const PicturePrints::Row& row = prints.rows[h.row];
        const auto g = std::ranges::find_if(out.groups, [&](const PictureGroup& of) { return same_picture(prints, prints.rows[of.files.front().row], row); });
        if (g != out.groups.end()) g->files.push_back(h);
        else out.groups.push_back({h.distance, false, {h}});
    }
    const auto sure = [&](float limit) {   // the first groups up to that limit, and how many have it at all
        const auto is = [&](const PictureGroup& g) { return apart[g.files.front().row].left <= limit; };
        return std::pair(std::ranges::find_if_not(out.groups, is) - out.groups.begin(), std::ranges::count_if(out.groups, is));
    };
    ptrdiff_t first = 0;
    if (const auto [near_enough, all] = sure(kSureLeft); all <= kMostSure) {
        first = near_enough;
    } else {
        out.plain = true;
        const auto [same, more] = sure(kSameLeft);
        if (near_enough && order_of(out.groups[0].files[0].row) < kClearly * order_of(out.groups[1].files[0].row)) first = 1;
        else if (more <= kMostSure) first = same;
    }
    out.sure = static_cast<size_t>(first);
    for (size_t i = 0; i < out.sure; ++i) out.groups[i].sure = true;
    if (out.groups.size() > most) out.groups.resize(most);
    out.sure = std::min(out.sure, out.groups.size());
    const auto pixels = [&](const PictureHit& h) { return int64_t{prints.rows[h.row].width} * prints.rows[h.row].height; };
    for (PictureGroup& g : out.groups)
        std::ranges::stable_sort(g.files, [&](const PictureHit& a, const PictureHit& b) { return pixels(a) > pixels(b); });
    out.state = out.groups.empty() ? PictureAnswer::State::Nothing : PictureAnswer::State::Found;
    return out;
}

} // namespace castlemist::extract
