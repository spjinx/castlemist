/// @file
/// @brief castlemist/extract/pose_file.h: a pose as text, and a pose of one body put on another.

#include "castlemist/extract/pose_file.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <map>
#include <utility>

#include "pose_math.h"

namespace castlemist::extract {

using namespace pose_math;

namespace {

constexpr std::string_view kFirstLine = "Castlemist pose 1";
constexpr size_t kMaxText = 4u << 20, kMaxBones = 4096;

/// A name as one line: no line ends, nothing a text file could not show.
std::string one_line(std::string_view s, size_t most) {
    std::string out;
    for (const char c : s) out += static_cast<unsigned char>(c) < 32 || c == 127 ? ' ' : c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    out.erase(0, std::min(out.find_first_not_of(' '), out.size()));
    if (out.size() > most) {
        size_t end = most;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) --end;   // not through a UTF-8 letter
        out.resize(end);
    }
    return out;
}

void put(std::string& out, float v, int digits) {
    char b[48];
    // Not printf: a German Windows would write a comma.
    const auto r = std::to_chars(b, b + sizeof b, v + 0.0f, std::chars_format::fixed, digits);
    std::string_view s(b, static_cast<size_t>(r.ptr - b));
    if (s.find('.') != std::string_view::npos) {
        while (s.back() == '0') s.remove_suffix(1);
        if (s.back() == '.') s.remove_suffix(1);
    }
    out += ' ';
    out += s == "-0" ? std::string_view("0") : s;
}

std::string_view word(std::string_view& line) {
    const size_t from = std::min(line.find_first_not_of(" \t"), line.size());
    line.remove_prefix(from);
    const std::string_view w = line.substr(0, line.find_first_of(" \t"));
    line.remove_prefix(w.size());
    return w;
}

template <size_t N> bool numbers(std::string_view line, std::array<float, N>& out, float most) {
    for (float& v : out) {
        const std::string_view w = word(line);
        const auto r = std::from_chars(w.data(), w.data() + w.size(), v);
        if (w.empty() || r.ec != std::errc() || r.ptr != w.data() + w.size() || !std::isfinite(v) || std::fabs(v) > most) return false;
    }
    return true;
}

/// The bone's own stretch, in the model's axes; the unit matrix at rest.
bool stretch(const PoseEditor& e, size_t i, M3& out) {
    M3 inv;
    if (!inverse(e.rig().joints[i].rest.lin, inv)) return false;
    out = mul(e.shape()[i].data(), inv.data());
    return true;
}

} // namespace

uint64_t pose_body(const PoseRig& rig) {
    uint64_t h = 14695981039346656037ull;   // FNV-1a
    const auto add = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) h = (h ^ (v >> (8 * i) & 0xff)) * 1099511628211ull;
    };
    for (const int i : rig.order) {
        const PoseJoint& j = rig.joints[static_cast<size_t>(i)];
        if (!j.handle) continue;
        for (const char c : j.name) add(static_cast<unsigned char>(c));
        for (const float v : {j.offset.x, j.offset.y, j.offset.z}) add(static_cast<uint64_t>(std::llround(v / rig.height * 500)));
    }
    return h;
}

PoseFile keep_pose(const PoseEditor& e, std::string name, std::string model) {
    PoseFile f;
    f.name = one_line(name, 120);
    f.model = one_line(model, 200);
    if (!e.on()) return f;
    const PoseRig& rig = e.rig();
    f.body = pose_body(rig);
    f.feet = e.feet_gap();
    for (const int at_ : rig.order) {
        const size_t i = static_cast<size_t>(at_);
        const PoseJoint& j = rig.joints[i];
        PoseFile::Bone b;
        b.name = j.name;
        const Q q = e.state().turn[i];
        if (differs(q, {}) > 1e-7f) {
            if (j.handle) b.turn = turn_of(j, q);
            else b.free = q;
        }
        const V3 off = (e.state().offset[i] - j.offset) * (1 / rig.height);
        if (length(off) > 2e-5f) b.move = off;
        M3 s;
        if (stretch(e, i, s)) {
            float d = 0;
            for (size_t k = 0; k < 9; ++k) d = std::max(d, std::fabs(s[k] - (k % 4 == 0 ? 1.0f : 0.0f)));
            if (d > 1e-3f) b.size = s;
        }
        if (b.turn || b.free || b.move || b.size) f.bones.push_back(std::move(b));
    }
    return f;
}

std::string write_pose(const PoseFile& f) {
    std::string out(kFirstLine);
    char id[24];
    std::snprintf(id, sizeof id, "%016llx", static_cast<unsigned long long>(f.body));
    out += "\nname " + one_line(f.name, 120) + "\nmodel " + one_line(f.model, 200) + "\nbody " + id + "\nfeet";
    put(out, f.feet, 5);
    out += '\n';
    for (const PoseFile::Bone& b : f.bones) {
        if (b.name.empty() || b.name.find_first_of(" \t\r\n") != std::string::npos) continue;
        const auto line = [&](const char* what, std::initializer_list<float> v, int digits) {
            out += std::string(what) + ' ' + b.name;
            for (const float x : v) put(out, x, digits);
            out += '\n';
        };
        if (b.turn) line("bone", {b.turn->bend, b.turn->side, b.turn->turn}, 3);
        if (b.free) line("free", {b.free->x, b.free->y, b.free->z, b.free->w}, 6);
        if (b.move) line("move", {b.move->x, b.move->y, b.move->z}, 6);
        if (b.size) {
            const auto& s = *b.size;
            line("size", {s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8]}, 5);
        }
    }
    return out;
}

std::optional<PoseFile> read_pose(std::string_view text) {
    if (text.size() > kMaxText) return std::nullopt;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);   // an editor's mark
    PoseFile f;
    std::map<std::string, size_t, std::less<>> at_name;
    bool first = true;
    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(line.size() + 1, text.size()));
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (std::exchange(first, false)) {
            if (line != kFirstLine) return std::nullopt;
            continue;
        }
        const std::string_view what = word(line);
        if (what == "name") f.name = one_line(line, 120);
        else if (what == "model") f.model = one_line(line, 200);
        else if (what == "body") {
            const std::string_view w = word(line);
            std::from_chars(w.data(), w.data() + w.size(), f.body, 16);
        } else if (what == "feet") {
            if (std::array<float, 1> v; numbers(line, v, 100)) f.feet = v[0];
        } else if (what == "bone" || what == "free" || what == "move" || what == "size") {
            const std::string_view name = word(line);
            if (name.empty()) continue;
            std::array<float, 3> three{};
            std::array<float, 4> four{};
            std::array<float, 9> nine{};
            const bool ok = what == "free" ? numbers(line, four, 1.01f) : what == "size" ? numbers(line, nine, 1000) : numbers(line, three, what == "bone" ? 360.0f : 100.0f);
            if (!ok) continue;
            auto it = at_name.find(name);
            if (it == at_name.end()) {
                if (f.bones.size() >= kMaxBones) continue;
                it = at_name.emplace(std::string(name), f.bones.size()).first;
                f.bones.emplace_back().name = std::string(name);
            }
            PoseFile::Bone& b = f.bones[it->second];
            if (what == "bone") b.turn = PoseTurn{three[0], three[1], three[2]};
            else if (what == "free") b.free = unit(Q{four[0], four[1], four[2], four[3]});
            else if (what == "move") b.move = PoseVec{three[0], three[1], three[2]};
            else b.size = nine;
        }
    }
    if (first) return std::nullopt;
    return f;
}

int apply_pose(PoseEditor& e, const PoseFile& f) {
    if (!e.on()) return 0;
    const PoseRig& rig = e.rig();
    const bool same_body = f.body != 0 && f.body == pose_body(rig);
    const size_t n = rig.joints.size();
    PoseState s;
    s.turn.assign(n, {});
    s.offset.resize(n);
    std::vector<M3> shape(n);
    for (size_t i = 0; i < n; ++i) {
        s.offset[i] = rig.joints[i].offset;
        std::copy_n(rig.joints[i].rest.lin, 9, shape[i].begin());
    }

    // Backs, necks and tails of another body may have more or fewer bones: the bend as a whole
    // is spread over the ones there are.
    using Key = std::pair<PoseRole, PoseSide>;
    const auto row = [](PoseRole r) { return r == PoseRole::Spine || r == PoseRole::Neck || r == PoseRole::Tail; };
    std::map<Key, std::vector<std::pair<int, PoseTurn>>> given;
    std::map<Key, std::vector<std::pair<int, int>>> here;
    if (!same_body) {
        for (const PoseFile::Bone& b : f.bones)
            if (const PoseName p = pose_name(b.name); b.turn && row(p.role)) given[{p.role, p.side}].push_back({p.number, *b.turn});
        for (size_t i = 0; i < n; ++i)
            if (const PoseJoint& j = rig.joints[i]; j.handle && row(j.role)) here[{j.role, j.side}].push_back({j.number, static_cast<int>(i)});
    }
    int used = 0;
    for (auto& [key, from] : given) {
        auto& to = here[key];
        if (to.empty()) continue;
        std::sort(to.begin(), to.end());
        int last = 0;   // bones of the file at rest are not in it
        for (const auto& g : from) last = std::max(last, g.first);
        const int count = std::max(last, 1), mine = static_cast<int>(to.size());
        for (int i = 0; i < mine; ++i) {
            PoseTurn sum;
            for (const auto& [number, t] : from) {   // the part of bone `number` that falls on this one
                const float a = static_cast<float>(std::max(number, 1) - 1) / static_cast<float>(count), b = a + 1.0f / static_cast<float>(count);
                const float lo = static_cast<float>(i) / static_cast<float>(mine), hi = lo + 1.0f / static_cast<float>(mine);
                const float share = std::max(0.0f, std::min(b, hi) - std::max(a, lo)) * static_cast<float>(count);
                sum.bend += t.bend * share, sum.side += t.side * share, sum.turn += t.turn * share;
            }
            const size_t k = static_cast<size_t>(to[static_cast<size_t>(i)].second);
            s.turn[k] = quat_of(rig.joints[k], sum);
        }
        used += static_cast<int>(from.size());
    }

    for (const PoseFile::Bone& b : f.bones) {
        const PoseName p = pose_name(b.name);
        int i = rig.find(b.name);
        if (i < 0 && !same_body && p.role != PoseRole::Other)
            for (size_t k = 0; k < n && i < 0; ++k) {
                const PoseJoint& j = rig.joints[k];
                if (j.handle && j.role == p.role && j.side == p.side && j.finger == p.finger && std::max(j.number, 1) == std::max(p.number, 1))
                    i = static_cast<int>(k);
            }
        if (i < 0) continue;
        const size_t k = static_cast<size_t>(i);
        const PoseJoint& j = rig.joints[k];
        const bool spread = !same_body && row(p.role);
        if (b.turn && !spread) s.turn[k] = quat_of(j, *b.turn), ++used;
        if (b.free && same_body) s.turn[k] = *b.free, ++used;
        if (b.move && (same_body || p.role == PoseRole::Body)) s.offset[k] = j.offset + *b.move * rig.height;
        if (b.size && same_body) shape[k] = mul(b.size->data(), j.rest.lin);
    }
    if (used == 0 && !f.bones.empty() && !same_body) return 0;
    if (!e.set_state(std::move(s), std::move(shape))) return 0;
    if (!same_body) e.stand(f.feet);   // shorter legs would hang in the air
    return std::max(used, 1);
}

} // namespace castlemist::extract
