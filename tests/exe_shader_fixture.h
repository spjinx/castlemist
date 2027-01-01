/// @file
/// @brief A made-up program file with shaders in it, for the tests of the game program's
///        shaders (castlemist/extract/exe_shaders.h). Nothing is copied from the game.

#pragma once

#include "material_view_fixture.h"

#include <cstdint>
#include <string>
#include <vector>

namespace exe_fixture {

using Bytes = std::vector<uint8_t>;
using material_fixture::bgfx_blob;
using material_fixture::dxbc;
using material_fixture::put16;
using material_fixture::put32;
using material_fixture::Uni;

/// A pixel shader for water: two values, one texture.
inline Bytes water_blob() {
    return bgfx_blob(true, {{"wtrprmp", 0x12, 1, 0, 1}, {"FogColorFar", 0x12, 1, 16, 1}, {"ssReflect", 0x30, 1, 2, 1}},
                     dxbc(true, 12, {{"TEXCOORD", 0, 0, 3}}, {{"SV_TARGET", 0, 0, 15}}), {}, 32);
}
/// The same code with another name, so another shader.
inline Bytes renamed_blob() {
    return bgfx_blob(true, {{"mystery", 0x12, 1, 0, 1}},
                     dxbc(true, 12, {{"TEXCOORD", 0, 0, 3}}, {{"SV_TARGET", 0, 0, 15}}), {}, 16);
}
inline Bytes compute_blob() {
    Bytes b = bgfx_blob(false, {{"HistParams", 2, 1, 0, 1}}, dxbc(false, 30, {}, {}), {}, 16);
    b[0] = 'C';
    return b;
}
/// @p blob as another build has it: other hashes and another constant buffer size.
inline Bytes rebuilt(Bytes blob) {
    blob[4] ^= 0x5a;
    blob[9] ^= 0x5a;
    blob[blob.size() - 2] ^= 0x10;
    return blob;
}
/// The same for OpenGL: its code is text, with only a zero byte after it.
inline Bytes opengl_blob() {
    const std::string text = "void main()\n{\n  gl_FragColor = vec4(1.0);\n}\n";
    Bytes b = bgfx_blob(true, {{"wtrprmp", 0x12, 1, 0, 1}}, Bytes(text.begin(), text.end()), {}, 16);
    b.resize(b.size() - 3);
    return b;
}

/// An AMAT packfile whose one chunk holds @p blobs with some bytes between them.
inline Bytes material_around(const std::vector<Bytes>& blobs) {
    Bytes chunk;
    for (const Bytes& b : blobs) {
        chunk.insert(chunk.end(), {1, 2, 3});
        chunk.insert(chunk.end(), b.begin(), b.end());
    }
    Bytes f = {'P', 'F', 4, 0, 0, 0, 12, 0, 'A', 'M', 'A', 'T', 'B', 'G', 'F', 'X'};
    put32(f, uint32_t(chunk.size() + 8));
    put16(f, 1);
    put16(f, 16);
    put32(f, 0);
    f.insert(f.end(), chunk.begin(), chunk.end());
    return f;
}

/// A 2 x 1 PNG, red and blue.
inline Bytes png() {
    return {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
            0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x02, 0x00, 0x00, 0x00, 0x7b, 0x40, 0xe8, 0xdd, 0x00, 0x00, 0x00,
            0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0xf8, 0xcf, 0x00, 0x04, 0xff, 0x01, 0x07, 0x00, 0x01, 0xff,
            0x3d, 0x7d, 0x8c, 0x49, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};
}

inline void add(Bytes& to, const Bytes& what) { to.insert(to.end(), what.begin(), what.end()); }
inline void junk(Bytes& to, size_t n) {
    for (size_t i = 0; i < n; ++i) to.push_back(uint8_t(i * 37 + 11));
}

/// Water twice loose and once in a material, a vertex shader in the material, the renamed
/// one, a compute one, one for OpenGL, two things that only look like shaders, and a picture.
inline Bytes program() {
    Bytes f = {'M', 'Z', 0x90, 0};
    junk(f, 61);
    add(f, {'V', 'S', 'H', 11, 'n', 'o', 't', ' ', 'o', 'n', 'e'});   // a string of the program
    Bytes cut = water_blob();
    cut.resize(cut.size() / 2);
    add(f, material_around({material_fixture::vertex_blob(), rebuilt(water_blob())}));
    junk(f, 5);
    add(f, water_blob());
    junk(f, 3);
    add(f, renamed_blob());
    add(f, opengl_blob());
    add(f, water_blob());
    add(f, compute_blob());
    junk(f, 40);
    add(f, png());
    junk(f, 9);
    add(f, cut);
    return f;
}

} // namespace exe_fixture
