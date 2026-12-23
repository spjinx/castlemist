#pragma once
/// @file
/// @brief Game 1:1's (gw2bgfx_view.cpp) uniform bookkeeping, kept free of bgfx so a test can
///        run it against a fake device: the host's handle per declared name, and the value a
///        declared uniform gets when nothing supplies one.
///
/// Both guard rare failures a real device rarely shows. bgfx has 512 uniform handles; past
/// them createUniform hands back an invalid handle, and setting that one indexes bgfx's
/// 512-entry table with 65535 (R41 M1). And a bgfx uniform not set for a draw keeps whatever
/// was set last, by any draw -- of this model, or of the one loaded before -- so a uniform no
/// source has a value for has to be set to something fixed, or the picture depends on what
/// came before (1e30269).

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace castlemist::render {

/// The host's uniform handles, one per name the loaded model's shaders declare. bgfx dedupes
/// uniforms by name internally, but the host still needs a handle per name to call setUniform.
/// Never holds an invalid handle: find() gives an invalid one for a name not held, and every
/// caller skips it.
///
/// @p Device is the uniform side of the device: `Handle` and `Type`, `static Handle invalid()`,
/// `static bool valid(Handle)`, `static const char* typeName(Type)`, `uint32_t inUse()` (the
/// uniforms bgfx counts as live), `void flush()` (one frame, which frees what was destroyed
/// before it), `Handle create(const std::string&, Type, uint16_t num)` and `void destroy(Handle)`.
template <class Device>
class Gw2bgfxUniformTable {
public:
    using Handle = typename Device::Handle;
    using Type = typename Device::Type;

    /// Makes the handle for @p name, or checks the one already made for it. Called for every
    /// uniform a draw's shaders declare BEFORE the shaders are made: bgfx makes each declared
    /// name again while parsing a shader and keeps whatever it gets, an invalid handle
    /// included, so a name has to be in hand by then -- after that, bgfx's own makes only add a
    /// reference. False, with @p why filled, when a new name would take the uniforms in use
    /// past @p budget or the device has no handle left, or when the name was already made as
    /// another type (bgfx asserts on that in a debug build and keeps the larger type in a
    /// release one, which would hand a matrix setter a vec4's worth of data). Uniforms freed
    /// since the last frame still count until the next frame frees them, so the first time a
    /// load runs short it flushes one frame (@p drained) and checks again.
    bool reserve(Device& dev, const std::string& name, Type type, uint16_t num, uint32_t budget, bool& drained,
                 std::string& why) {
        auto it = held_.find(name);
        if (it != held_.end()) {
            if (it->second.type == type) return true;
            why = "uniform '" + name + "' is declared as both " + Device::typeName(it->second.type) + " and " +
                  Device::typeName(type);
            return false;
        }
        if (dev.inUse() >= budget && !drained) {
            drained = true;
            dev.flush();
        }
        const uint32_t inUse = dev.inUse();
        Handle h = Device::invalid();
        if (inUse < budget) h = dev.create(name, type, std::max<uint16_t>(1, num));
        if (!Device::valid(h)) {
            why = "out of uniform handles at '" + name + "' (" + std::to_string(inUse) + " of " +
                  std::to_string(budget) + " in use)";
            return false;
        }
        held_[name] = Held{h, type};
        return true;
    }

    /// The handle reserve() made for @p name, or an invalid one for a name it did not.
    Handle find(const std::string& name) const {
        auto it = held_.find(name);
        return it != held_.end() ? it->second.handle : Device::invalid();
    }

    /// Gives every handle back, with the model that declared them.
    void release(Device& dev) {
        for (auto& kv : held_)
            if (Device::valid(kv.second.handle)) dev.destroy(kv.second.handle);
        held_.clear();
    }

    /// Gives back the handles of every name not in @p used: a part of the model went.
    void release_unused(Device& dev, const std::set<std::string>& used) {
        std::erase_if(held_, [&](const auto& kv) {
            if (used.count(kv.first)) return false;
            if (Device::valid(kv.second.handle)) dev.destroy(kv.second.handle);
            return true;
        });
    }

    size_t size() const { return held_.size(); }

private:
    struct Held {
        Handle handle;
        Type type;
    };
    std::map<std::string, Held> held_;
};

/// What setUniform gets for a declared non-sampler: @p num elements at @p data.
struct Gw2bgfxUniformValue {
    const float* data;
    uint16_t num;
};

/// Zeros for the largest uniform bgfx can hold under a name (255 Mat4s), whichever type it
/// settled on: what the Shader view's cbuffers start out as (game_fill_cb).
inline const float* gw2bgfx_uniform_zeros() {
    static const std::vector<float> zeros(255 * 16, 0.0f);
    return zeros.data();
}

/// The value of the declared uniform @p name (array length @p declaredNum) once the names a
/// draw loop fills itself are out of the way (matrices, bones, camera, screen, time, a clip):
/// a live override, else the draw's material constant, else the engine table, each one vec4;
/// else zeros, @p declaredNum elements (at least one). Never nothing: a uniform left unset
/// keeps the last draw's value. Each map is name -> a struct with a `float v[4]`.
template <class Overrides, class MatConsts, class Engine>
Gw2bgfxUniformValue gw2bgfx_uniform_value(const std::string& name, uint8_t declaredNum, const Overrides& overrides,
                                          const MatConsts& matConsts, const Engine& engine) {
    if (auto ov = overrides.find(name); ov != overrides.end()) return {ov->second.v, 1};
    if (auto mc = matConsts.find(name); mc != matConsts.end()) return {mc->second.v, 1};
    if (auto eg = engine.find(name); eg != engine.end()) return {eg->second.v, 1};
    return {gw2bgfx_uniform_zeros(), std::max<uint16_t>(1, declaredNum)};
}

} // namespace castlemist::render
