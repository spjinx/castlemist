/// @file
/// @brief The .stl file of a print, and the check of a finished mesh (check_print).

#include "castlemist/exportgltf/print_export.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <numeric>
#include <string_view>

#include "castlemist/core/write_atomic.h"

namespace castlemist::exportgltf {
namespace {

/// Per point, the number of the place it is at.
std::vector<uint32_t> places(const std::vector<std::array<float, 3>>& points, uint32_t& count) {
    std::vector<uint32_t> order(points.size()), place(points.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return points[a] < points[b]; });
    count = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        if (i && points[order[i]] != points[order[i - 1]]) ++count;
        place[order[i]] = count;
    }
    if (!order.empty()) ++count;
    return place;
}

} // namespace

PrintCheck check_print(const PrintMesh& mesh) {
    PrintCheck c;
    c.triangles = mesh.triangles.size();
    if (mesh.triangles.empty()) return c;
    uint32_t count = 0;
    const std::vector<uint32_t> place = places(mesh.points, count);
    std::vector<uint32_t> group(count);
    std::iota(group.begin(), group.end(), 0u);
    const auto root = [&](uint32_t i) {
        while (group[i] != i) i = group[i] = group[group[i]];
        return i;
    };
    double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
    std::vector<uint64_t> edges;   // the lower place, the higher one, and which way
    edges.reserve(mesh.triangles.size() * 3);
    for (const auto& t : mesh.triangles) {
        const uint32_t p[3] = {place[t[0]], place[t[1]], place[t[2]]};
        double e[3], f[3];
        for (size_t k = 0; k < 3; ++k) {
            e[k] = double(mesh.points[t[1]][k]) - double(mesh.points[t[0]][k]);
            f[k] = double(mesh.points[t[2]][k]) - double(mesh.points[t[0]][k]);
            for (const uint32_t i : t) lo[k] = std::min(lo[k], double(mesh.points[i][k])), hi[k] = std::max(hi[k], double(mesh.points[i][k]));
            const uint32_t a = p[k], b = p[(k + 1) % 3];
            edges.push_back((uint64_t{std::min(a, b)} << 33) | (uint64_t{std::max(a, b)} << 1) | (a > b));
        }
        const double n[3] = {e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
        if (p[0] == p[1] || p[1] == p[2] || p[0] == p[2] || !(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] > 0)) ++c.flat_triangles;
        group[root(p[0])] = root(p[1]);
        group[root(p[1])] = root(p[2]);
    }
    std::sort(edges.begin(), edges.end());
    for (size_t i = 0; i < edges.size();) {
        size_t j = i, up = 0;
        for (; j < edges.size() && edges[j] >> 1 == edges[i] >> 1; ++j) up += edges[j] & 1;
        if (j - i != 2) ++c.bad_edges;
        else if (up != 1) ++c.turned_edges;
        i = j;
    }
    std::vector<double> volume(count, 0);
    std::vector<uint8_t> used(count, 0);
    for (const auto& t : mesh.triangles) {
        const auto &a = mesh.points[t[0]], &b = mesh.points[t[1]], &d = mesh.points[t[2]];
        const uint32_t r = root(place[t[0]]);
        used[r] = 1;
        volume[r] += (double(a[0]) * (double(b[1]) * d[2] - double(b[2]) * d[1]) + double(a[1]) * (double(b[2]) * d[0] - double(b[0]) * d[2]) +
                      double(a[2]) * (double(b[0]) * d[1] - double(b[1]) * d[0])) / 6;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (!used[i]) continue;
        ++c.pieces;
        c.inside_out += !(volume[i] > 0);
        c.volume_mm3 += volume[i];
    }
    for (size_t k = 0; k < 3; ++k) c.size_mm[k] = hi[k] - lo[k];
    return c;
}

std::vector<uint8_t> stl_bytes(const PrintMesh& mesh) {
    std::vector<uint8_t> out(84 + mesh.triangles.size() * 50, 0);
    // Not "solid": that is how a text .stl starts.
    static constexpr char kHead[] = "Binary STL, millimetres, Z up. Made with Castlemist.";
    std::memcpy(out.data(), kHead, sizeof kHead - 1);
    const auto n = static_cast<uint32_t>(mesh.triangles.size());
    std::memcpy(&out[80], &n, 4);
    uint8_t* p = out.data() + 84;
    for (const auto& t : mesh.triangles) {
        float f[12];
        double e[3], g[3];
        for (size_t k = 0; k < 3; ++k) {
            e[k] = double(mesh.points[t[1]][k]) - double(mesh.points[t[0]][k]);
            g[k] = double(mesh.points[t[2]][k]) - double(mesh.points[t[0]][k]);
            for (size_t c = 0; c < 3; ++c) f[3 + c * 3 + k] = mesh.points[t[c]][k];
        }
        const double m[3] = {e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0]};
        const double len = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
        for (size_t k = 0; k < 3; ++k) f[k] = len > 0 ? static_cast<float>(m[k] / len) : 0.0f;
        std::memcpy(p, f, sizeof f);
        p += 50;
    }
    return out;
}

bool read_stl(const std::vector<uint8_t>& bytes, PrintMesh& out) {
    out = {};
    uint32_t n = 0;
    if (bytes.size() < 84) return false;
    std::memcpy(&n, &bytes[80], 4);
    if (bytes.size() != 84 + static_cast<size_t>(n) * 50) return false;
    std::vector<std::array<float, 3>> all(static_cast<size_t>(n) * 3);
    for (size_t t = 0; t < n; ++t) std::memcpy(all[t * 3].data(), &bytes[84 + t * 50 + 12], 36);
    uint32_t count = 0;
    const std::vector<uint32_t> place = places(all, count);
    out.points.resize(count);
    for (size_t i = 0; i < all.size(); ++i) out.points[place[i]] = all[i];
    for (size_t t = 0; t < n; ++t) out.triangles.push_back({place[t * 3], place[t * 3 + 1], place[t * 3 + 2]});
    return true;
}

bool write_stl(const PrintMesh& mesh, const std::string& path, std::string* error) {
    const std::vector<uint8_t> bytes = stl_bytes(mesh);
    std::string why;
    const std::filesystem::path to(std::u8string(path.begin(), path.end()));
    if (core::write_atomic(to, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), why)) return true;
    if (error) *error = why;
    return false;
}

std::string print_second_path(const std::string& path) {
    const size_t dot = path.rfind('.'), slash = path.find_last_of("/\\");
    const size_t at = dot == std::string::npos || (slash != std::string::npos && dot < slash) ? path.size() : dot;
    return path.substr(0, at) + "-separate" + path.substr(at);
}

} // namespace castlemist::exportgltf
