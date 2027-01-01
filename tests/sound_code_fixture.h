/// @file
/// @brief Writes byte code for a sound script's handlers, and small scripts that carry it.
#pragma once

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/sound_code.h"
#include "castlemist/native/gw2model.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace sound_code_fixture {

namespace ex = castlemist::extract;

inline uint64_t tok(const std::string& name) { return castlemist::model::tokenizeBoneName(name); }

/// The functions the tests call, by their number in the game's table.
enum Fn : uint16_t {
    PlayHandler = 0, PlayMetaSound = 1, SetCue = 2, GetGlobalProperty = 3, GetScriptProperty = 4, SetScriptProperty = 6, GetRandom = 7,
    StopMetaSound = 9, MetaSoundExists = 12, IsMetaSoundPlaying = 13, PlayMetaSoundEx = 18, CallHandler = 23, PopValue = 24, PushValue = 25, GetMapId = 43, GArray = 76,
    ArrayCount = 78, ArrayAdd = 79, ArrayGet = 80, HandlerExists = 118, MathMax = 131, MathClamp = 133,
};

/// Byte code, one call an instruction. Labels: `here()` is the offset of the next one.
struct Code {
    std::vector<uint8_t> bytes;

    uint16_t here() const { return static_cast<uint16_t>(bytes.size()); }
    Code& op(uint8_t o) { bytes.push_back(o); return *this; }
    Code& load(uint8_t local) { return op(0x01).op(local); }
    /// Stores the top of the stack and drops it, as a line "x = ..." does.
    Code& store(uint8_t local) { return op(0x02).op(local).op(0x05); }
    Code& num(float v) {
        op(0x03).op(0x01);
        uint8_t b[4];
        std::memcpy(b, &v, 4);
        bytes.insert(bytes.end(), b, b + 4);
        return *this;
    }
    Code& word(const std::string& name) {
        op(0x04).op(0x02);
        const uint64_t t = tok(name);
        for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<uint8_t>(t >> (8 * i)));
        return *this;
    }
    Code& add() { return op(0x06); }
    Code& less() { return op(0x0a); }
    Code& equal() { return op(0x0b); }
    Code& call(uint16_t f) { return op(0x12).u16(f); }
    Code& end() { return op(0x00); }
    /// A jump whose target is filled in by to(): returns the place of the target.
    size_t jump(uint8_t o) {
        op(o).u16(0);
        return bytes.size() - 2;
    }
    size_t jump_if_not() { return jump(0x0f); }
    size_t jump_if() { return jump(0x10); }
    size_t jump() { return jump(0x11); }
    void to(size_t place, uint16_t target) {
        bytes[place] = static_cast<uint8_t>(target);
        bytes[place + 1] = static_cast<uint8_t>(target >> 8);
    }
    void to_here(size_t place) { to(place, here()); }
    Code& u16(uint16_t v) {
        bytes.push_back(static_cast<uint8_t>(v));
        bytes.push_back(static_cast<uint8_t>(v >> 8));
        return *this;
    }
    /// x = the script's property @p name
    Code& read(const std::string& name, uint8_t local) { return word(name).call(GetScriptProperty).store(local); }
    Code& play(const std::string& name) { return word(name).call(PlayMetaSound); }
};

/// A script with those sounds, handlers and properties. Each sound names one file, 100 + its index.
inline ex::SoundScriptView script(const std::vector<std::string>& sounds, const std::vector<std::pair<std::string, Code>>& handlers,
                                  const std::vector<std::pair<std::string, std::string>>& properties = {},
                                  const std::vector<std::pair<std::string, uint32_t>>& uses = {}) {
    ex::SoundScriptView v;
    v.ok = true;
    for (const std::string& n : sounds) {
        ex::ScriptSound s;
        s.name = tok(n);
        s.label = n;
        ex::ScriptFile f;
        f.fileId = 100 + static_cast<uint32_t>(v.sounds.size());
        s.files.push_back(f);
        v.sounds.push_back(std::move(s));
    }
    for (const auto& [n, code] : handlers) {
        ex::ScriptHandler h;
        h.name = tok(n);
        h.label = n;
        h.code = code.bytes;
        v.handlers.push_back(std::move(h));
    }
    for (const auto& [n, value] : properties) {
        ex::ScriptProperty p;
        p.name = tok(n);
        p.label = n;
        p.tokenValue = tok(value);
        p.tokenLabel = value;
        v.properties.push_back(std::move(p));
    }
    for (const auto& [n, file] : uses) {
        ex::ScriptReference r;
        r.name = tok(n);
        r.label = n;
        r.fileId = file;
        v.references.push_back(std::move(r));
    }
    return v;
}

/// "step": the sound "foot" + the ground, where sand01 is "snd" and anything else "drt".
inline Code step_handler() {
    Code c;
    c.read("terraintype", 0);
    c.load(0).word("sand01").equal();
    const size_t other = c.jump_if_not();
    c.word("snd").store(0);
    const size_t done = c.jump();
    c.to_here(other);
    c.word("drt").store(0);
    c.to_here(done);
    c.word("foot").load(0).add().call(PlayMetaSound).end();
    return c;
}

} // namespace sound_code_fixture
