/// @file
/// @brief Comparing two states of a map (map_changes.h).

#include "castlemist/world/map_changes.h"

#include "castlemist/format/map_markers.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/props.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <map>
#include <tuple>
#include <utility>

#include <nlohmann/json.hpp>

namespace castlemist::world {
namespace {

using What = MapChange::What;
using How = MapChange::How;

constexpr double kDegrees = 180.0 / 3.14159265358979323846;
constexpr float kSameTurn = 1.5f;      // degrees
constexpr float kSameSize = 0.015f;    // of the size
constexpr float kSamePlacePart = 24;   // a zone, a water or a marker that is no further off did not move
constexpr float kSwapPlace = 12;       // another model this near stands at the same place
constexpr size_t kPartners = 16;       // how many near ones of its kind a prop looks at
constexpr float kNoReach = 60;         // a prop whose reach is not known counts as this big

double apart(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return std::hypot(static_cast<double>(a[0]) - b[0], static_cast<double>(a[1]) - b[1], static_cast<double>(a[2]) - b[2]);
}

/// The angle between two turns, in degrees.
double turned(const NotedProp& a, const NotedProp& b) {
    if (a.turn == b.turn) return 0;
    float m[16], n[16];
    const float zero[3] = {0, 0, 0};
    client_world_matrix(zero, a.turn.data(), 1, m);
    client_world_matrix(zero, b.turn.data(), 1, n);
    double trace = 0;
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r) trace += static_cast<double>(m[c * 4 + r]) * n[c * 4 + r];
    return std::acos(std::clamp((trace - 1) / 2, -1.0, 1.0)) * kDegrees;
}
double resized(const NotedProp& a, const NotedProp& b) {
    if (!(a.size > 0) || !(b.size > 0)) return a.size == b.size ? 1 : 0;
    return static_cast<double>(b.size) / a.size;
}
bool same_size(const NotedProp& a, const NotedProp& b) { return std::fabs(resized(a, b) - 1) <= kSameSize; }
float reach_of(const NotedProp& p) { return p.reach > 0 ? p.reach : kNoReach; }

// ------------------------------------------------------------------ props --

struct Pair {
    double far = 0;
    uint32_t a = 0, b = 0;
};

/// Pairs @p from and @p to, the nearest first, no further apart than @p most, and takes them out of both.
/// Of each only its nearest kPartners are looked at: many equal things in a row would make millions of pairs.
template <typename Ok, typename Take>
void pair_up(std::vector<uint32_t>& from, std::vector<uint32_t>& to, const std::vector<NotedProp>& before, const std::vector<NotedProp>& now,
             float most, Ok&& ok, Take&& take) {
    if (from.empty() || to.empty()) return;
    std::ranges::sort(to, {}, [&](uint32_t i) { return std::pair(now[i].pos[0], i); });
    std::vector<Pair> pairs, near;
    for (const uint32_t a : from) {
        const NotedProp& p = before[a];
        near.clear();
        double worst = most;
        // Outward from its own place along the west-east line, until that alone is too far.
        const auto mid = std::ranges::lower_bound(to, p.pos[0], {}, [&](uint32_t i) { return now[i].pos[0]; });
        auto left = mid, right = mid;
        while (true) {
            const double l = left != to.begin() ? std::fabs(static_cast<double>(p.pos[0]) - now[*(left - 1)].pos[0]) : std::numeric_limits<double>::infinity();
            const double r = right != to.end() ? std::fabs(static_cast<double>(now[*right].pos[0]) - p.pos[0]) : std::numeric_limits<double>::infinity();
            if (std::min(l, r) > worst) break;
            const uint32_t b = l <= r ? *--left : *right++;
            const double far = apart(p.pos, now[b].pos);
            if (far > worst || !ok(p, now[b])) continue;
            near.insert(std::ranges::upper_bound(near, far, {}, &Pair::far), Pair{far, a, b});
            if (near.size() > kPartners) near.pop_back();
            if (near.size() == kPartners) worst = near.back().far;
        }
        pairs.insert(pairs.end(), near.begin(), near.end());
    }
    std::ranges::sort(pairs, {}, [](const Pair& p) { return std::tuple(p.far, p.a, p.b); });
    std::map<uint32_t, bool> a_gone, b_gone;   // of the few that are left, not of the whole map
    for (const Pair& p : pairs) {
        if (a_gone.contains(p.a) || b_gone.contains(p.b)) continue;
        a_gone[p.a] = b_gone[p.b] = true;
        take(p.a, p.b);
    }
    std::erase_if(from, [&](uint32_t i) { return a_gone.contains(i); });
    std::erase_if(to, [&](uint32_t i) { return b_gone.contains(i); });
}

void compare_props(const MapNote& before, const MapNote& now, MapChanges& out) {
    struct Left {
        std::vector<uint32_t> before, now;
    };
    const auto usable = [](const NotedProp& p) { return std::ranges::all_of(p.pos, [](float v) { return std::isfinite(v); }); };
    std::map<uint32_t, Left> by_model;
    for (uint32_t i = 0; i < before.props.size(); ++i)
        if (usable(before.props[i])) by_model[before.props[i].file_id].before.push_back(i);
    for (uint32_t i = 0; i < now.props.size(); ++i)
        if (usable(now.props[i])) by_model[now.props[i].file_id].now.push_back(i);

    const auto add = [&](How how, const NotedProp* a, const NotedProp* b, float weight) {
        MapChange& c = out.all.emplace_back();
        c.how = how;
        if (a) c.before = *a;
        if (b) c.after = *b;
        c.at = b ? b->pos : a->pos;
        c.from = a ? a->pos : b->pos;
        c.reach = reach_of(b ? *b : *a);
        c.weight = weight;
    };
    const auto pair = [&](uint32_t i, uint32_t j) {
        const NotedProp &a = before.props[i], &b = now.props[j];
        const double far = apart(a.pos, b.pos), turn = turned(a, b), size = resized(a, b);
        const float reach = std::max(reach_of(a), reach_of(b));
        if (far > kSamePropPlace) return add(How::Moved, &a, &b, static_cast<float>(std::min(reach / 2.0, 4 * far) + std::min(far, 4.0 * reach) / 4));
        const auto by_turn = static_cast<float>(turn / 180), by_size = static_cast<float>(std::min(std::fabs(size - 1), 1.0));
        const bool other_size = std::fabs(size - 1) > kSameSize;
        if (other_size && (by_size >= by_turn || turn <= kSameTurn)) return add(How::Resized, &a, &b, reach * (0.1f + by_size));
        if (turn > kSameTurn) add(How::Turned, &a, &b, reach * (0.1f + by_turn / 2));
    };
    const auto any = [](const NotedProp&, const NotedProp&) { return true; };
    std::vector<uint32_t> gone, fresh;
    for (auto& [model, left] : by_model) {
        // What stands as it stood goes first: of a row that lost one post, only that post is left over.
        pair_up(left.before, left.now, before.props, now.props, kSamePropPlace,
                [](const NotedProp& a, const NotedProp& b) { return same_size(a, b) && turned(a, b) <= kSameTurn; }, [](uint32_t, uint32_t) {});
        pair_up(left.before, left.now, before.props, now.props, kSamePropPlace, any, pair);
        // One that kept its size is more likely the same one than a nearer one of another size.
        pair_up(left.before, left.now, before.props, now.props, kFarthestMove, same_size, pair);
        pair_up(left.before, left.now, before.props, now.props, kFarthestMove, any, pair);
        gone.insert(gone.end(), left.before.begin(), left.before.end());
        fresh.insert(fresh.end(), left.now.begin(), left.now.end());
    }
    pair_up(gone, fresh, before.props, now.props, kSwapPlace, any, [&](uint32_t i, uint32_t j) {
        const NotedProp &a = before.props[i], &b = now.props[j];
        // The pieces that a map has for itself are saved under new numbers when somebody works on the map.
        if (a.shape && a.shape == b.shape && same_size(a, b) && turned(a, b) <= kSameTurn) return void(++out.same_shape);
        add(How::Swapped, &a, &b, std::max(reach_of(a), reach_of(b)));
    });
    for (const uint32_t i : gone) add(How::Gone, &before.props[i], nullptr, reach_of(before.props[i]));
    for (const uint32_t i : fresh) add(How::New, nullptr, &now.props[i], reach_of(now.props[i]));
}

// ----------------------------------------------------------------- ground --

/// Puts the squares of @p on that lie at most @p step squares apart together.
std::vector<std::vector<uint32_t>> patches(const std::vector<uint8_t>& on, int nx, int ny, int step) {
    std::vector<std::vector<uint32_t>> out;
    std::vector<uint8_t> seen(on.size());
    for (uint32_t start = 0; start < on.size(); ++start) {
        if (!on[start] || seen[start]) continue;
        std::vector<uint32_t> patch(1, start);
        seen[start] = 1;
        for (size_t i = 0; i < patch.size(); ++i) {
            const int x = static_cast<int>(patch[i]) % nx, y = static_cast<int>(patch[i]) / nx;
            for (int py = std::max(0, y - step); py <= std::min(ny - 1, y + step); ++py)
                for (int px = std::max(0, x - step); px <= std::min(nx - 1, x + step); ++px) {
                    const auto at = static_cast<uint32_t>(py * nx + px);
                    if (!on[at] || seen[at]) continue;
                    seen[at] = 1;
                    patch.push_back(at);
                }
        }
        out.push_back(std::move(patch));
    }
    return out;
}

/// The mean height of the squares of @p g that make up a square of @p side with that north-west corner; kNone when one of
/// them has no ground.
float mean_over(const NotedGround& g, float x, float y, float side) {
    const int x0 = static_cast<int>(std::lround((x - g.west) / g.side)), y0 = static_cast<int>(std::lround((g.north - y) / g.side));
    const int n = std::max(1, static_cast<int>(std::lround(side / g.side)));
    double sum = 0;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const float z = g.at(x0 + i, y0 + j);
            if (z == NotedGround::kNone) return z;
            sum += z;
        }
    return static_cast<float>(sum / (n * n));
}

void compare_ground(const NotedGround& a, const NotedGround& b, MapChanges& out) {
    const bool had = !a.empty() && a.side > 0, has = !b.empty() && b.side > 0;
    if (!had && !has) return;
    // Squares of the coarser of the two, over all that either has.
    const NotedGround& grid = !had ? b : !has || a.side >= b.side ? a : b;
    NotedGround& d = out.ground;
    d.side = grid.side;
    d.west = grid.west;
    d.north = grid.north;
    double east = d.west, south = d.north;
    for (const NotedGround* g : {&a, &b}) {
        if (g->empty() || !(g->side > 0)) continue;
        d.west -= std::max(0.0f, std::round((d.west - g->west) / d.side)) * d.side;
        d.north += std::max(0.0f, std::round((g->north - d.north) / d.side)) * d.side;
        east = std::max(east, static_cast<double>(g->west) + static_cast<double>(g->nx) * g->side);
        south = std::min(south, static_cast<double>(g->north) - static_cast<double>(g->ny) * g->side);
    }
    const double wide = std::round((east - d.west) / d.side), high = std::round((d.north - south) / d.side);
    if (!(wide >= 1 && high >= 1 && wide * high <= 1 << 24)) {   // damaged numbers
        d = {};
        return;
    }
    d.nx = static_cast<int>(wide);
    d.ny = static_cast<int>(high);
    const auto n = static_cast<size_t>(d.nx) * static_cast<size_t>(d.ny);
    d.z.assign(n, NotedGround::kNone);
    enum : size_t { Other, New, Gone, Kinds };
    std::array<std::vector<uint8_t>, Kinds> on;
    for (auto& v : on) v.resize(n);
    std::vector<float> height(n);
    for (int y = 0; y < d.ny; ++y)
        for (int x = 0; x < d.nx; ++x) {
            const size_t i = static_cast<size_t>(y) * static_cast<size_t>(d.nx) + static_cast<size_t>(x);
            const float wx = d.west + static_cast<float>(x) * d.side, wy = d.north - static_cast<float>(y) * d.side;
            const float was = had ? mean_over(a, wx, wy, d.side) : NotedGround::kNone, is = has ? mean_over(b, wx, wy, d.side) : NotedGround::kNone;
            const bool old_one = was != NotedGround::kNone, new_one = is != NotedGround::kNone;
            height[i] = new_one ? is : was;
            if (old_one && new_one) {
                d.z[i] = was - is;   // up = -Z
                on[Other][i] = std::fabs(d.z[i]) >= kGroundStep;
            } else if (old_one || new_one) {
                on[new_one ? New : Gone][i] = 1;
            }
        }
    const auto mid_x = [&](uint32_t i) { return d.west + (static_cast<float>(static_cast<int>(i) % d.nx) + 0.5f) * d.side; };
    const auto mid_y = [&](uint32_t i) { return d.north - (static_cast<float>(static_cast<int>(i) / d.nx) + 0.5f) * d.side; };
    for (size_t k = 0; k < Kinds; ++k)
        for (std::vector<uint32_t>& patch : patches(on[k], d.nx, d.ny, k == Other ? 2 : 1)) {
            MapChange& c = out.all.emplace_back();
            c.what = What::Ground;
            double x = 0, y = 0, sum = 0;
            float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
            for (const uint32_t i : patch) {
                const float px = mid_x(i), py = mid_y(i);
                x += px;
                y += py;
                lo[0] = std::min(lo[0], px), hi[0] = std::max(hi[0], px);
                lo[1] = std::min(lo[1], py), hi[1] = std::max(hi[1], py);
                if (k != Other) continue;
                c.up = std::max(c.up, d.z[i]);
                c.down = std::max(c.down, -d.z[i]);
                sum += std::fabs(d.z[i]);
            }
            const auto count = static_cast<double>(patch.size());
            // Its place is the square nearest to its middle: the middle itself can be outside of a bent one.
            const uint32_t mid = *std::ranges::min_element(patch, {}, [&](uint32_t i) { return std::hypot(mid_x(i) - x / count, mid_y(i) - y / count); });
            c.at = c.from = {mid_x(mid), mid_y(mid), height[mid]};
            c.reach = std::hypot(hi[0] - lo[0] + d.side, hi[1] - lo[1] + d.side) / 2;
            c.how = k == New ? How::New : k == Gone ? How::Gone : c.down == 0 ? How::Raised : c.up == 0 ? How::Lowered : How::Changed;
            const double size = std::sqrt(count) * d.side / 2;   // a small dent in a wide place is still a small change
            c.weight = static_cast<float>(k == Other ? size * std::min(1.0, 0.15 + sum / count / 200) : size);
            c.squares = std::move(patch);
        }
}

// ------------------------------------------------------ zones and the rest --

/// Pairs the things of two lists that have the same key: first those that are the same in all, then the nearest.
template <typename T, typename Same, typename Key, typename Two, typename One>
void pair_lists(const std::vector<T>& before, const std::vector<T>& now, Same&& same, Key&& key, Two&& two, One&& one) {
    std::multimap<decltype(key(before.front())), uint32_t> by_key;
    for (uint32_t j = 0; j < now.size(); ++j) by_key.emplace(key(now[j]), j);
    std::vector<uint8_t> done(now.size());
    std::vector<uint32_t> open;
    for (uint32_t i = 0; i < before.size(); ++i) {
        bool found = false;
        for (auto [it, end] = by_key.equal_range(key(before[i])); it != end && !found; ++it)
            if (!done[it->second] && same(before[i], now[it->second])) found = done[it->second] = 1;
        if (!found) open.push_back(i);
    }
    for (const uint32_t i : open) {
        uint32_t best = UINT32_MAX;
        for (auto [it, end] = by_key.equal_range(key(before[i])); it != end; ++it)
            if (!done[it->second] && (best == UINT32_MAX || apart(before[i].pos, now[it->second].pos) < apart(before[i].pos, now[best].pos))) best = it->second;
        if (best == UINT32_MAX) {
            one(before[i], false);
            continue;
        }
        done[best] = 1;
        two(before[i], now[best]);
    }
    for (uint32_t j = 0; j < now.size(); ++j)
        if (!done[j]) one(now[j], true);
}

What what_of(NotedPart::Kind k) {
    return k == NotedPart::Kind::Area ? What::Zone : k == NotedPart::Kind::Plants ? What::Plants : What::Water;
}

MapChange& add_part(MapChanges& out, How how, const NotedPart& p, const NotedPart& old) {
    MapChange& c = out.all.emplace_back();
    c.what = what_of(p.kind);
    c.how = how;
    c.kind = static_cast<uint8_t>(p.kind);
    c.at = p.pos;
    c.from = old.pos;
    c.reach = std::max(p.reach, 100.0f);
    c.weight = c.reach / 4;   // wide, and nothing to see but its edge
    c.name = p.name;
    return c;
}

/// Zones and water.
void compare_parts(const std::vector<NotedPart>& before, const std::vector<NotedPart>& now, MapChanges& out) {
    // The same shape at the same place under another number is the same zone.
    std::vector<NotedPart> a, b;
    pair_lists(before, now, [](const NotedPart& p, const NotedPart& q) { return apart(p.pos, q.pos) <= kSamePlacePart; },
               [](const NotedPart& p) { return std::pair(p.kind, p.shape); },
               [&](const NotedPart& p, const NotedPart& q) { a.push_back(p), b.push_back(q); },
               [&](const NotedPart& p, bool fresh) { (fresh ? b : a).push_back(p); });
    pair_lists(a, b, [](const NotedPart&, const NotedPart&) { return false; }, [](const NotedPart& p) { return std::pair(p.kind, p.key); },
               [&](const NotedPart& p, const NotedPart& q) {
                   if (p.kind == NotedPart::Kind::Sea) {
                       MapChange& c = add_part(out, q.pos[2] < p.pos[2] ? How::Raised : How::Lowered, q, p);
                       c.up = p.pos[2] - q.pos[2];
                       c.weight = 2000;
                       return;
                   }
                   const bool as_large = std::fabs(p.reach - q.reach) <= kSamePlacePart;
                   add_part(out, apart(p.pos, q.pos) > kSamePlacePart && as_large ? How::Moved : How::Changed, q, p);
               },
               [&](const NotedPart& p, bool fresh) {
                   MapChange& c = add_part(out, fresh ? How::New : How::Gone, p, p);
                   if (p.kind == NotedPart::Kind::Sea) c.weight = 4000;
               });
}

/// The squares of plants that changed, those beside each other together.
void compare_plants(const std::vector<NotedPart>& before, const std::vector<NotedPart>& now, MapChanges& out) {
    std::vector<std::pair<NotedPart, How>> plants;
    pair_lists(before, now, [](const NotedPart& p, const NotedPart& q) { return p.shape == q.shape; }, [](const NotedPart& p) { return p.key; },
               [&](const NotedPart&, const NotedPart& q) { plants.push_back({q, How::Changed}); },
               [&](const NotedPart& p, bool fresh) { plants.push_back({p, fresh ? How::New : How::Gone}); });
    const auto cell = [](const NotedPart& p) { return std::pair(static_cast<int32_t>(p.key >> 32), static_cast<int32_t>(p.key & 0xFFFFFFFFu)); };
    std::map<std::pair<int32_t, int32_t>, size_t> at;
    for (size_t i = 0; i < plants.size(); ++i) at.try_emplace(cell(plants[i].first), i);
    std::vector<uint8_t> seen(plants.size());
    for (size_t start = 0; start < plants.size(); ++start) {
        if (seen[start]) continue;
        std::vector<size_t> patch{start};
        seen[start] = 1;
        for (size_t i = 0; i < patch.size(); ++i) {
            const auto [x, y] = cell(plants[patch[i]].first);
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (const auto it = at.find({x + dx, y + dy}); it != at.end() && !seen[it->second]) {
                        seen[it->second] = 1;
                        patch.push_back(it->second);
                    }
        }
        double x = 0, y = 0;
        How how = plants[start].second;
        for (const size_t i : patch) {
            x += plants[i].first.pos[0];
            y += plants[i].first.pos[1];
            if (plants[i].second != how) how = How::Changed;
        }
        const auto n = static_cast<double>(patch.size());
        const auto far = [&](size_t i) { return std::hypot(plants[i].first.pos[0] - x / n, plants[i].first.pos[1] - y / n); };
        const NotedPart& mid = plants[*std::ranges::min_element(patch, {}, far)].first;
        MapChange& c = add_part(out, how, mid, mid);
        c.count = patch.size();
        c.reach = static_cast<float>(far(*std::ranges::max_element(patch, {}, far))) + mid.reach;
        c.weight = static_cast<float>(std::sqrt(n)) * mid.reach / 8;
    }
}

void compare_markers(const MapNote& before, const MapNote& now, MapChanges& out) {
    out.markers_compared = before.markers_known && now.markers_known;
    if (!out.markers_compared) return;
    const auto put = [&](How how, const NotedMarker& m, const NotedMarker& old) {
        MapChange& c = out.all.emplace_back();
        c.what = What::Marker;
        c.how = how;
        c.kind = m.kind;
        c.at = m.pos;
        c.from = old.pos;
        c.reach = 100;
        c.weight = 400;   // rare, and what a player looks for
        c.name = m.name;
    };
    const auto near_enough = [](const NotedMarker& p, const NotedMarker& q) { return apart(p.pos, q.pos) <= kSamePlacePart; };
    // One without a number of its own (a vista, a hero point) is known by its place, and a moved one is another one.
    std::vector<NotedMarker> a, b, a_bare, b_bare;
    for (const NotedMarker& m : before.markers) (m.id ? a : a_bare).push_back(m);
    for (const NotedMarker& m : now.markers) (m.id ? b : b_bare).push_back(m);
    pair_lists(a, b,
               [&](const NotedMarker& p, const NotedMarker& q) { return near_enough(p, q) && p.shape == q.shape && p.name_text == q.name_text; },
               [](const NotedMarker& m) { return std::pair(m.kind, m.id); },
               [&](const NotedMarker& p, const NotedMarker& q) {
                   put(!near_enough(p, q) && p.shape == q.shape ? How::Moved : How::Changed, q, p);
               },
               [&](const NotedMarker& p, bool fresh) { put(fresh ? How::New : How::Gone, p, p); });
    pair_lists(a_bare, b_bare, near_enough, [](const NotedMarker& m) { return m.kind; },
               [&](const NotedMarker& p, const NotedMarker& q) { put(How::Moved, q, p); },
               [&](const NotedMarker& p, bool fresh) { put(fresh ? How::New : How::Gone, p, p); });
}

// ------------------------------------------------------------------ words --

std::string metres(double units) {
    const double m = std::fabs(units) * static_cast<double>(kMetresPerMapUnit);
    char b[40];
    std::snprintf(b, sizeof b, m < 9.95 ? "%.1f m" : "%.0f m", m);
    return b;
}

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

std::string at_least_one(double n) { return std::to_string(std::max(1L, std::lround(n))); }

const char* how_name(How h) {
    constexpr const char* kNames[kMapChangeHows] = {"new", "gone", "moved", "turned", "resized", "swapped", "raised", "lowered", "changed"};
    return kNames[static_cast<size_t>(h)];
}
const char* what_name(What w) {
    constexpr const char* kNames[kMapChangeWhats] = {"prop", "ground", "plants", "zone", "water", "marker"};
    return kNames[static_cast<size_t>(w)];
}

} // namespace

size_t MapChanges::count(What w) const { return static_cast<size_t>(std::ranges::count(all, w, &MapChange::what)); }
size_t MapChanges::count(What w, How h) const {
    return static_cast<size_t>(std::ranges::count_if(all, [&](const MapChange& c) { return c.what == w && c.how == h; }));
}

MapChanges compare_maps(const MapNote& before, const MapNote& now) {
    MapChanges out;
    out.props_before = before.props.size();
    out.props_now = now.props.size();
    compare_props(before, now, out);
    compare_ground(before.ground, now.ground, out);
    const auto parts = [](const MapNote& n, bool plants) {
        std::vector<NotedPart> some;
        for (const NotedPart& p : n.parts)
            if ((p.kind == NotedPart::Kind::Plants) == plants) some.push_back(p);
        return some;
    };
    compare_parts(parts(before, false), parts(now, false), out);
    compare_plants(parts(before, true), parts(now, true), out);
    compare_markers(before, now, out);
    std::ranges::stable_sort(out.all, std::greater{}, &MapChange::weight);
    return out;
}

std::string changes_summary(const MapChanges& changes) {
    std::string s;
    const auto say = [&](const std::string& part) { s += (s.empty() ? "" : ", ") + part; };
    using Words = std::initializer_list<std::pair<How, const char*>>;
    // The first of a kind names it: "41 props new, 3 gone".
    const auto kinds = [&](What w, const char* one, const char* many, Words hows) {
        bool named = false;
        for (const auto& [how, word] : hows) {
            const size_t n = changes.count(w, how);
            if (!n) continue;
            say(grouped(n) + " " + (named ? "" : std::string(n == 1 ? one : many) + " ") + word);
            named = true;
        }
    };
    const auto places = [&](What w, std::string thing) {
        const size_t n = changes.count(w);
        if (!n) return;
        if (s.empty()) thing[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(thing[0])));
        say(thing + " changed in " + grouped(n) + (n == 1 ? " place" : " places"));
    };
    kinds(What::Prop, "prop", "props",
          {{How::New, "new"}, {How::Gone, "gone"}, {How::Moved, "moved"}, {How::Turned, "turned"}, {How::Resized, "of another size"}, {How::Swapped, "swapped for another"}});
    places(What::Ground, "ground");
    places(What::Plants, "plants");
    const Words rest = {{How::New, "new"}, {How::Gone, "gone"}, {How::Moved, "moved"}, {How::Raised, "higher"}, {How::Lowered, "lower"}, {How::Changed, "changed"}};
    kinds(What::Water, "water area", "water areas", rest);
    kinds(What::Zone, "zone", "zones", rest);
    kinds(What::Marker, "marker", "markers", rest);
    return s.empty() ? "Nothing you can see changed" : s;
}

std::string change_words(const MapChange& c) {
    const std::string most = c.what == What::Ground ? "Up to " : "";
    switch (c.how) {
    case How::New: return "New";
    case How::Gone: return "Gone";
    case How::Moved: return "Moved " + metres(apart(c.at, c.from));
    case How::Turned: return "Turned " + at_least_one(turned(c.before, c.after)) + "\xC2\xB0";
    case How::Resized: {
        const double r = resized(c.before, c.after);
        if (!(r > 0)) return "Another size";
        return at_least_one(std::fabs(r - 1) * 100) + (r > 1 ? "% larger" : "% smaller");
    }
    case How::Swapped: return "Another model";
    case How::Raised: return most + metres(c.up) + " higher";
    case How::Lowered: return most + metres(c.what == What::Ground ? c.down : c.up) + " lower";
    case How::Changed: return c.what == What::Ground ? "Up to " + metres(c.up) + " higher and " + metres(c.down) + " lower" : "Changed";
    }
    return {};
}

std::string change_thing(const MapChange& c) {
    switch (c.what) {
    case What::Prop: return "Model " + std::to_string(c.how == How::Gone ? c.before.file_id : c.after.file_id);
    case What::Ground: return "Ground";
    case What::Plants:
    case What::Zone:
    case What::Water: return noted_part_name(static_cast<NotedPart::Kind>(c.kind));
    case What::Marker: return castlemist::format::marker_kind_name(static_cast<castlemist::format::MarkerKind>(c.kind));
    }
    return {};
}

nlohmann::json changes_json(const MapChanges& changes, const std::function<std::string(uint32_t)>& name) {
    using nlohmann::json;
    const auto place = [](const std::array<float, 3>& p) { return json::array({p[0], p[1], p[2]}); };
    const auto prop = [&](const NotedProp& p) {
        json j{{"fileId", p.file_id}, {"at", place(p.pos)}, {"turn", place(p.turn)}, {"size", p.size}};
        if (p.prop != NotedProp::kNoNumber) j["prop"] = p.prop;
        if (std::string n = name ? name(p.file_id) : std::string(); !n.empty()) j["name"] = std::move(n);
        return j;
    };
    json counts = json::object();
    for (size_t w = 0; w < kMapChangeWhats; ++w)
        for (size_t h = 0; h < kMapChangeHows; ++h)
            if (const size_t n = changes.count(static_cast<What>(w), static_cast<How>(h))) counts[what_name(static_cast<What>(w))][how_name(static_cast<How>(h))] = n;
    json rows = json::array();
    for (const MapChange& c : changes.all) {
        json j{{"what", what_name(c.what)}, {"how", how_name(c.how)}, {"words", change_words(c)}, {"at", place(c.at)}, {"reach", c.reach}};
        if (c.what == What::Prop) {
            if (c.how != How::New) j["before"] = prop(c.before);
            if (c.how != How::Gone) j["now"] = prop(c.after);
        } else {
            j["thing"] = change_thing(c);
            if (!c.name.empty()) j["name"] = c.name;
            if (c.how == How::Moved) j["from"] = place(c.from);
        }
        if (c.what == What::Ground) {
            j["squares"] = c.squares.size();
            j["higher"] = c.up;
            j["lower"] = c.down;
        }
        if (c.what == What::Plants) j["squares"] = c.count;
        rows.push_back(std::move(j));
    }
    return {{"summary", changes_summary(changes)}, {"propsBefore", changes.props_before}, {"propsNow", changes.props_now}, {"sameShape", changes.same_shape}, {"groundSquare", changes.ground.side},
            {"markersCompared", changes.markers_compared}, {"counts", std::move(counts)}, {"changes", std::move(rows)}};
}

} // namespace castlemist::world
