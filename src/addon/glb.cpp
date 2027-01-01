/// @file
/// @brief read_glb (castlemist/addon/answer.h).
///
/// Every number of the file is an index or an offset somebody else wrote: view() and at() check
/// each one, and the whole of what a file can ask for is limited before anything is made.

#include "castlemist/addon/answer.h"

#include "castlemist/core/bytes.h"
#include "castlemist/format/wic_image.h"
#include "json_in.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace castlemist::addon {
namespace {

using nlohmann::json;

constexpr uint32_t kFloat = 5126, kU8 = 5121, kU16 = 5123, kU32 = 5125;
constexpr size_t kNodesMost = 20'000, kPicturesMost = 64, kPictureBytesMost = 512u << 20, kIndicesMost = 3 * kPointsMost;

[[noreturn]] void bad(const std::string& why) { throw std::runtime_error(why); }

/// The whole number @p name of @p j; @p fallback without one.
uint64_t number(const json& j, const char* name, std::optional<uint64_t> fallback = std::nullopt) {
    const auto it = j.is_object() ? j.find(name) : j.end();
    if (!j.is_object() || it == j.end()) {
        if (fallback) return *fallback;
        bad(std::string("\"") + name + "\" is missing");
    }
    if (!it->is_number_unsigned()) bad(std::string("\"") + name + "\" is no whole number");
    return it->get<uint64_t>();
}
bool has(const json& j, const char* name) { return j.is_object() && j.contains(name); }

const json& item(const json& root, const char* list, uint64_t i) {
    const auto it = root.find(list);
    if (it == root.end() || !it->is_array() || i >= it->size() || !(*it)[i].is_object())
        bad(std::string("it names one of \"") + list + "\" that is not there");
    return (*it)[i];
}

/// @p n finite numbers of the list @p name into @p out. False when there is no such list.
bool numbers(const json& j, const char* name, size_t n, float* out) {
    if (!has(j, name)) return false;
    const json& v = j[name];
    if (!v.is_array() || v.size() != n) bad(std::string("\"") + name + "\" has the wrong length");
    for (size_t i = 0; i < n; ++i) {
        if (!v[i].is_number()) bad(std::string("\"") + name + "\" has something that is no number");
        out[i] = v[i].get<float>();
        if (!std::isfinite(out[i])) bad(std::string("\"") + name + "\" has a number that is too large");
    }
    return true;
}

std::string name_of(const json& j) {
    if (!has(j, "name") || !j["name"].is_string()) return {};
    std::string s = clean_text(j["name"].get_ref<const std::string&>().substr(0, 200));
    std::replace(s.begin(), s.end(), '\n', ' ');
    return s;
}

using Matrix = std::array<double, 16>;   // column-major, as glTF has it
constexpr Matrix kIdentity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

Matrix times(const Matrix& a, const Matrix& b) {
    Matrix r{};
    for (size_t c = 0; c < 4; ++c)
        for (size_t i = 0; i < 4; ++i)
            for (size_t k = 0; k < 4; ++k) r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k];
    return r;
}

Matrix local_of(const json& node) {
    float m[16];
    if (numbers(node, "matrix", 16, m)) {
        Matrix out;
        std::copy(m, m + 16, out.begin());
        return out;
    }
    float t[3] = {0, 0, 0}, q[4] = {0, 0, 0, 1}, s[3] = {1, 1, 1};
    numbers(node, "translation", 3, t);
    numbers(node, "rotation", 4, q);
    numbers(node, "scale", 3, s);
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    return {(1 - 2 * (y * y + z * z)) * s[0], 2 * (x * y + z * w) * s[0], 2 * (x * z - y * w) * s[0], 0,
            2 * (x * y - z * w) * s[1], (1 - 2 * (x * x + z * z)) * s[1], 2 * (y * z + x * w) * s[1], 0,
            2 * (x * z + y * w) * s[2], 2 * (y * z - x * w) * s[2], (1 - 2 * (x * x + y * y)) * s[2], 0,
            t[0], t[1], t[2], 1};
}

class Glb {
public:
    explicit Glb(const std::vector<uint8_t>& file) {
        const core::Bytes b(file.data(), file.size());
        if (file.size() < 20 || b.u32(0) != 0x46546C67) bad("it is no .glb file");
        if (b.u32(4) != 2) bad("it is not glTF 2.0");
        const size_t end = std::min<size_t>(b.u32(8), file.size());
        size_t at = 12;
        std::string_view text;
        while (at + 8 <= end) {
            const size_t size = b.u32(at);
            const uint32_t kind = b.u32(at + 4);
            at += 8;
            if (size > end - at) bad("it is cut off");
            if (kind == 0x4E4F534A && text.empty()) text = {reinterpret_cast<const char*>(file.data() + at), size};
            else if (kind == 0x004E4942 && !bin_) bin_ = file.data() + at, bin_size_ = size;
            at += size + (4 - size % 4) % 4;
        }
        std::string why;
        auto j = read_json(text, why);
        if (!j || !j->is_object()) bad(j ? "its description is no object" : why);
        root_ = std::move(*j);
        if (has(root_, "extensionsRequired") && !root_["extensionsRequired"].empty()) bad("it needs a glTF extension Castlemist does not read");
    }

    Model read() {
        materials();
        uint64_t scene = number(root_, "scene", 0);
        if (has(root_, "scenes")) {
            const json& s = item(root_, "scenes", scene);
            if (has(s, "nodes") && s["nodes"].is_array())
                for (const json& n : s["nodes"]) walk(n, kIdentity);
        }
        if (out_.meshes.empty()) bad("it has no triangles");
        if (left_out_) out_.note = "Lines, points and other parts that are no triangles were left out.";
        return std::move(out_);
    }

private:
    json root_;
    const uint8_t* bin_ = nullptr;
    size_t bin_size_ = 0;
    Model out_;
    size_t nodes_ = 0, points_ = 0, indices_ = 0;
    bool left_out_ = false;

    struct View {
        const uint8_t* at = nullptr;
        size_t size = 0, stride = 0;
    };
    View view(uint64_t i) const {
        const json& v = item(root_, "bufferViews", i);
        const uint64_t offset = number(v, "byteOffset", 0), size = number(v, "byteLength");
        if (number(v, "buffer") != 0 || !bin_) bad("its data is in another file");
        if (offset > bin_size_ || size > bin_size_ - offset) bad("it points past its end");
        const uint64_t stride = number(v, "byteStride", 0);
        if (stride > 252) bad("a \"byteStride\" is too large");
        return {bin_ + offset, static_cast<size_t>(size), static_cast<size_t>(stride)};
    }

    /// The numbers of accessor @p i, checked: count, and each one's place by at().
    struct Numbers {
        const uint8_t* at0 = nullptr;
        size_t count = 0, stride = 0;
        uint32_t kind = 0;
        size_t wide = 0;   // bytes of one number
        double value(size_t i, size_t c) const {
            const uint8_t* p = at0 + i * stride + c * wide;
            switch (kind) {
            case kFloat: { float f; std::memcpy(&f, p, 4); return f; }
            case kU16: { uint16_t v; std::memcpy(&v, p, 2); return v; }
            case kU32: { uint32_t v; std::memcpy(&v, p, 4); return v; }
            default: return *p;
            }
        }
    };
    Numbers accessor(uint64_t i, const char* type, size_t parts) const {
        const json& a = item(root_, "accessors", i);
        if (has(a, "sparse") || !has(a, "bufferView")) bad("it has a kind of list Castlemist does not read");
        if (!has(a, "type") || a["type"] != type) bad("a list has the wrong type");
        Numbers n;
        n.kind = static_cast<uint32_t>(std::min<uint64_t>(number(a, "componentType"), 0xFFFF));
        n.wide = n.kind == kFloat || n.kind == kU32 ? 4 : n.kind == kU16 ? 2 : n.kind == kU8 ? 1 : 0;
        if (!n.wide) bad("a list has numbers of a kind Castlemist does not read");
        const View v = view(number(a, "bufferView"));
        const uint64_t offset = number(a, "byteOffset", 0), count = number(a, "count");
        const size_t one = parts * n.wide;
        n.stride = v.stride ? v.stride : one;
        if (count > kIndicesMost) bad("it is too large");
        if (n.stride < one || offset > v.size || (count && (v.size - offset < one || (count - 1) > (v.size - offset - one) / n.stride)))
            bad("a list goes past its end");
        n.at0 = v.at + offset;
        n.count = static_cast<size_t>(count);
        return n;
    }

    void materials() {
        if (has(root_, "images") && root_["images"].is_array()) {
            size_t bytes = 0;
            for (size_t i = 0; i < root_["images"].size() && i < kPicturesMost; ++i) {
                const json& image = item(root_, "images", i);
                Picture p;
                // One named by an address is never fetched.
                if (has(image, "bufferView")) {
                    const View v = view(number(image, "bufferView"));
                    const bool known = v.size > 8 && (std::memcmp(v.at, "\x89PNG\r\n\x1a\n", 8) == 0 || std::memcmp(v.at, "\xFF\xD8\xFF", 3) == 0);
                    if (auto got = known && bytes < kPictureBytesMost ? wic::decode(v.at, v.size, 4096) : std::nullopt)
                        p = {got->width, got->height, std::move(got->rgba)};
                }
                bytes += p.rgba.size();
                out_.pictures.push_back(std::move(p));
            }
        }
        if (!has(root_, "materials") || !root_["materials"].is_array()) return;
        for (size_t i = 0; i < root_["materials"].size() && i < 4096; ++i) {
            const json& m = item(root_, "materials", i);
            Model::Material to;
            to.name = name_of(m);
            if (has(m, "pbrMetallicRoughness")) {
                const json& pbr = m["pbrMetallicRoughness"];
                numbers(pbr, "baseColorFactor", 4, to.colour.data());
                if (has(pbr, "baseColorTexture")) {
                    const json& texture = item(root_, "textures", number(pbr["baseColorTexture"], "index"));
                    if (has(texture, "source")) {
                        const uint64_t source = number(texture, "source");
                        if (source < out_.pictures.size() && !out_.pictures[source].rgba.empty()) to.picture = static_cast<int>(source);
                    }
                }
            }
            out_.materials.push_back(std::move(to));
        }
    }

    // Each node once for each parent that names it, at most kNodesMost in all: a circle ends there.
    void walk(const json& top, const Matrix& root) {
        std::vector<std::pair<uint64_t, Matrix>> todo;
        const auto add = [&todo](const json& index, const Matrix& at) {
            if (!index.is_number_unsigned()) bad("a node's number is no whole number");
            if (todo.size() > kNodesMost) bad("it has too many nodes");
            todo.emplace_back(index.get<uint64_t>(), at);
        };
        add(top, root);
        while (!todo.empty()) {
            const auto [index, above] = todo.back();
            todo.pop_back();
            if (++nodes_ > kNodesMost) bad("it has too many nodes");
            const json& node = item(root_, "nodes", index);
            const Matrix here = times(above, local_of(node));
            if (has(node, "mesh")) mesh(number(node, "mesh"), here, name_of(node));
            if (has(node, "children") && node["children"].is_array())
                for (const json& c : node["children"]) add(c, here);
        }
    }

    void mesh(uint64_t index, const Matrix& at, const std::string& node_name) {
        const json& m = item(root_, "meshes", index);
        if (!has(m, "primitives") || !m["primitives"].is_array()) return;
        const std::string name = name_of(m);
        for (const json& p : m["primitives"]) {
            if (!p.is_object() || !has(p, "attributes") || !has(p["attributes"], "POSITION")) continue;
            if (number(p, "mode", 4) != 4) {
                left_out_ = true;
                continue;
            }
            if (out_.meshes.size() >= 4096) bad("it has too many parts");
            triangles(p, at, name.empty() ? node_name : name);
        }
    }

    void triangles(const json& p, const Matrix& at, const std::string& name) {
        const json& lists = p["attributes"];
        const Numbers place = accessor(number(lists, "POSITION"), "VEC3", 3);
        if (place.kind != kFloat) bad("its points are no plain numbers");
        points_ += place.count;
        if (points_ > kPointsMost) bad("it has too many points (" + std::to_string(kPointsMost) + " at most)");
        std::optional<Numbers> normal, uv;
        if (has(lists, "NORMAL")) normal = accessor(number(lists, "NORMAL"), "VEC3", 3);
        if (has(lists, "TEXCOORD_0")) uv = accessor(number(lists, "TEXCOORD_0"), "VEC2", 2);
        if ((normal && (normal->count != place.count || normal->kind != kFloat)) || (uv && uv->count != place.count)) bad("its lists have different lengths");

        Model::Mesh out;
        out.name = name;
        if (has(p, "material")) {
            const uint64_t material = number(p, "material");
            if (material < out_.materials.size()) out.material = static_cast<int>(material);
        }
        out.points.resize(place.count);
        // A mirrored or squeezed part: normals go by the cofactors, which stay right for both.
        const auto cofactor = [&at](size_t r, size_t c) {
            const auto a = [&at](size_t i, size_t k) { return at[(k % 3) * 4 + i % 3]; };
            return a(r + 1, c + 1) * a(r + 2, c + 2) - a(r + 1, c + 2) * a(r + 2, c + 1);
        };
        double turn[9];
        for (size_t r = 0; r < 3; ++r)
            for (size_t c = 0; c < 3; ++c) turn[r * 3 + c] = cofactor(r, c);
        const double mirrored = at[0] * turn[0] + at[4] * turn[1] + at[8] * turn[2] < 0 ? -1 : 1;
        bool normals = normal.has_value();
        for (size_t i = 0; i < place.count; ++i) {
            Model::Point& to = out.points[i];
            for (size_t r = 0; r < 3; ++r) {
                double v = at[12 + r];
                for (size_t c = 0; c < 3; ++c) v += at[c * 4 + r] * place.value(i, c);
                if (!(std::abs(v) < 1e9)) bad("a point is too far away");
                to.at[r] = static_cast<float>(v);
            }
            if (normal) {
                double n[3], sum = 0;
                for (size_t r = 0; r < 3; ++r) {
                    n[r] = 0;
                    for (size_t c = 0; c < 3; ++c) n[r] += mirrored * turn[r * 3 + c] * normal->value(i, c);
                    sum += n[r] * n[r];
                }
                sum = std::sqrt(sum);
                if (sum > 0 && std::isfinite(sum)) for (size_t r = 0; r < 3; ++r) to.normal[r] = static_cast<float>(n[r] / sum);
                else normals = false;
            }
            if (uv)
                for (size_t c = 0; c < 2; ++c) {
                    const double v = uv->value(i, c) / (uv->kind == kU8 ? 255.0 : uv->kind == kU16 ? 65535.0 : 1.0);
                    to.uv[c] = std::isfinite(v) ? static_cast<float>(v) : 0.0f;
                }
        }
        if (has(p, "indices")) {
            const Numbers list = accessor(number(p, "indices"), "SCALAR", 1);
            if (list.kind == kFloat) bad("its triangles are no whole numbers");
            indices_ += list.count;
            if (indices_ > kIndicesMost) bad("it has too many triangles");
            out.indices.reserve(list.count);
            for (size_t i = 0; i < list.count; ++i) {
                const auto v = static_cast<uint32_t>(list.value(i, 0));
                if (v >= place.count) bad("a triangle names a point that is not there");
                out.indices.push_back(v);
            }
        } else {
            indices_ += place.count;
            for (size_t i = 0; i < place.count; ++i) out.indices.push_back(static_cast<uint32_t>(i));
        }
        out.indices.resize(out.indices.size() / 3 * 3);
        if (out.indices.empty()) return;
        // Turned over by a mirror: its triangles would face inward.
        if (mirrored < 0)
            for (size_t i = 0; i < out.indices.size(); i += 3) std::swap(out.indices[i + 1], out.indices[i + 2]);
        if (!normals) make_normals(out);
        out_.meshes.push_back(std::move(out));
    }

    static void make_normals(Model::Mesh& m) {
        std::vector<std::array<double, 3>> sum(m.points.size());
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            const float *a = m.points[m.indices[i]].at, *b = m.points[m.indices[i + 1]].at, *c = m.points[m.indices[i + 2]].at;
            const double e[3] = {double(b[0]) - a[0], double(b[1]) - a[1], double(b[2]) - a[2]};
            const double g[3] = {double(c[0]) - a[0], double(c[1]) - a[1], double(c[2]) - a[2]};
            const double n[3] = {e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0]};
            for (size_t k = 0; k < 3; ++k)
                for (size_t r = 0; r < 3; ++r) sum[m.indices[i + k]][r] += n[r];
        }
        for (size_t i = 0; i < m.points.size(); ++i) {
            const double l = std::sqrt(sum[i][0] * sum[i][0] + sum[i][1] * sum[i][1] + sum[i][2] * sum[i][2]);
            for (size_t r = 0; r < 3; ++r) m.points[i].normal[r] = l > 0 ? static_cast<float>(sum[i][r] / l) : (r == 1 ? 1.0f : 0.0f);
        }
    }
};

} // namespace

std::optional<Model> read_glb(const std::vector<uint8_t>& bytes, std::string& why) {
    try {
        return Glb(bytes).read();
    } catch (const std::exception& e) {
        why = e.what();
        return std::nullopt;
    }
}

} // namespace castlemist::addon
