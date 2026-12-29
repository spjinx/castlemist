/// @file
/// @brief Tests for ModelLoadOptions and the clip-token bookkeeping (model_preview.cpp).

#include "test_framework.h"

#include "internal.h"

#include "granny_blob_builder.h"

using castlemist::extract::append_decoded_clips;

CM_TEST(model_load, clip_tokens_stay_parallel_when_one_fails) {
    std::vector<castlemist::model::AnimClip> clips(3);
    clips[0].token = 463;    clips[0].bankFileId = 10;   // "on"
    clips[1].token = 6351;   clips[1].bankFileId = 11;   // "off"
    clips[2].token = 464399; clips[2].bankFileId = 12;   // "open"
    ModelPreview out;
    append_decoded_clips(clips, out, [](const castlemist::model::AnimClip& c) {
        castlemist::granny::Anim a;
        a.valid = c.token != 6351;
        return a;
    });
    const std::vector<uint64_t> allTok = {463, 6351, 464399}, okTok = {463, 464399};
    const std::vector<uint32_t> okBank = {10, 12};
    CHECK(out.animationTokens == allTok);
    CHECK_EQ(out.animClips.size(), (size_t)2);
    CHECK(out.animClipTokens == okTok);
    CHECK_EQ(out.animClipBank.size(), (size_t)2);
    CHECK(out.animClipBank == okBank);
}

CM_TEST(model_load, no_clips_leaves_all_empty) {
    ModelPreview out;
    append_decoded_clips({}, out, [](const castlemist::model::AnimClip&) { return castlemist::granny::Anim{}; });
    CHECK(out.animationTokens.empty());
    CHECK(out.animClips.empty());
    CHECK(out.animClipTokens.empty());
    CHECK(out.animClipBank.empty());
}

// N7: a malformed clip is its own case. It is not decoded into animClips (so the
// parallel arrays and the bgfx view's clip indices stay as they were), and it is
// recorded in animClipErrors with its token, bank and the decoder's fault. An
// empty or absent clip is not an error.
CM_TEST(model_load, malformed_clip_is_reported_not_appended) {
    using castlemist::granny::Anim;
    using castlemist::granny::Status;
    std::vector<castlemist::model::AnimClip> clips(4);
    clips[0].token = 1; clips[0].bankFileId = 0;    // ok
    clips[1].token = 2; clips[1].bankFileId = 77;   // malformed
    clips[2].token = 3; clips[2].bankFileId = 0;    // empty (no track groups)
    clips[3].token = 4; clips[3].bankFileId = 0;    // absent (no blob)
    ModelPreview out;
    append_decoded_clips(clips, out, [](const castlemist::model::AnimClip& c) {
        Anim a;
        if (c.token == 1) { a.status = Status::Ok; a.valid = true; a.name = "idle"; }
        if (c.token == 2) {
            a.status = Status::Malformed;
            a.error = "tg0.tt3.ori.data: span 0x400 + 12 x 1 bytes runs past the end of the 900-byte blob";
            a.name = "walk";
        }
        if (c.token == 3) a.status = Status::Empty;
        return a;
    });
    const std::vector<uint64_t> allTok = {1, 2, 3, 4}, okTok = {1};
    CHECK(out.animationTokens == allTok);
    CHECK_EQ(out.animClips.size(), (size_t)1);
    CHECK(out.animClipTokens == okTok);
    CHECK_EQ(out.animClipErrors.size(), (size_t)1);
    if (out.animClipErrors.size() == 1) {
        CHECK_EQ(out.animClipErrors[0].token, (uint64_t)2);
        CHECK_EQ(out.animClipErrors[0].bankFileId, 77u);
        CHECK(out.animClipErrors[0].message.find("tg0.tt3.ori.data") != std::string::npos);
    }
}

// The production decode end to end (R19 L1): real synthetic blobs through the
// overload ModelPreview uses (granny::decodeClip, no test-supplied decoder), so
// the test fails if the production path stops forwarding a clip's pointer width
// or its malformed/empty split. Order: valid 64-bit, malformed, empty, valid
// 32-bit, absent.
CM_TEST(model_load, production_decode_keeps_order_and_reports_the_bad_clip) {
    using namespace granny_test;
    std::vector<castlemist::model::AnimClip> clips(5);
    clips[0].token = 101; clips[0].bankFileId = 0;  clips[0].ptrSize = 8; clips[0].rawGranny = build(8, fullSpec());
    clips[1].token = 102; clips[1].bankFileId = 77; clips[1].ptrSize = 4; clips[1].rawGranny = build(4, fullSpec());
    clips[1].rawGranny.resize(clips[1].rawGranny.size() - 1);            // cut short: Malformed
    AnimSpec empty; empty.groups.clear();
    clips[2].token = 103; clips[2].ptrSize = 4; clips[2].rawGranny = build(4, empty);
    AnimSpec second = fullSpec(); second.name = "second"; second.duration = 3.0f;
    clips[3].token = 104; clips[3].bankFileId = 5; clips[3].ptrSize = 4; clips[3].rawGranny = build(4, second);
    clips[4].token = 105;                                                 // no blob
    ModelPreview out;
    append_decoded_clips(clips, out);
    const std::vector<uint64_t> allTok = {101, 102, 103, 104, 105}, okTok = {101, 104};
    const std::vector<uint32_t> okBank = {0, 5};
    CHECK(out.animationTokens == allTok);
    CHECK(out.animClipTokens == okTok);
    CHECK(out.animClipBank == okBank);
    CHECK_EQ(out.animClips.size(), (size_t)2);
    if (out.animClips.size() == 2) {
        // Read at the wrong width the 64-bit clip is Malformed, so a decoded name,
        // duration and 7 tracks show its width was forwarded.
        CHECK_EQ(out.animClips[0].name, std::string("clip"));
        CHECK_EQ(out.animClips[0].duration, 2.0f);
        CHECK_EQ(out.animClips[0].tracks.size(), (size_t)7);
        CHECK_EQ(out.animClips[1].name, std::string("second"));
        CHECK_EQ(out.animClips[1].duration, 3.0f);
    }
    CHECK_EQ(out.animClipErrors.size(), (size_t)1);
    if (out.animClipErrors.size() == 1) {
        CHECK_EQ(out.animClipErrors[0].token, (uint64_t)102);
        CHECK_EQ(out.animClipErrors[0].bankFileId, 77u);
        CHECK_EQ(out.animClipErrors[0].name, std::string("clip"));
        CHECK(!out.animClipErrors[0].message.empty());
    }
}

CM_TEST(model_load, options_default_decode_everything) {
    ModelLoadOptions o;
    CHECK(o.wantGame && o.decodeTextures);
    CHECK(!o.blendShapes);   // maps, worlds and the character ripper take none
    CHECK(!o.clothMeshes);   // they add it themselves
}

CM_TEST(model_load, blend_shapes_by_name_at_rest) {
    castlemist::model::Mesh mesh;
    mesh.vertices.resize(3);
    auto shape = [&](const char* name, uint32_t index, float x) {
        castlemist::model::MorphTargetRaw t;
        t.token = castlemist::model::tokenizeBoneName(name);
        t.positions.push_back({index, {x, 0, 0}});
        mesh.morphTargets.push_back(t);
    };
    shape("blow", 0, 1);
    shape("still", 1, 0);     // moves nothing: left out
    shape("blow", 2, 3);      // the token lost its digit
    shape("", 1, 5);
    shape("outside", 3, 9);
    const std::vector<MorphTargetCPU> got = castlemist::extract::game_blend_shapes(mesh);
    CHECK_EQ(got.size(), size_t{3});
    CHECK_EQ(got[0].name, std::string("blow"));
    CHECK_EQ(got[1].name, std::string("blow 2"));
    CHECK_EQ(got[2].name, std::string("shape"));
    CHECK(got[1].delta == (std::vector<float>{0, 0, 0, 0, 0, 0, 3, 0, 0}));
    for (const MorphTargetCPU& t : got) {
        CHECK_EQ(t.weight, 0.0f);
        CHECK_EQ(t.moved, 1u);
    }
}

#include <chrono>
#include <cstdio>
#include <random>

#include "castlemist/native/cmp_compress_method0.hpp"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2_atex.hpp"

using castlemist::extract::AtexHeader;
using castlemist::extract::estimate_mip_count;
using castlemist::extract::parse_atex_header;

CM_TEST(model_load, prefix_decode_matches_full) {
    std::mt19937 rng(7);
    std::vector<uint8_t> in(300 * 1024);
    for (size_t i = 0; i < in.size(); ++i) in[i] = (i % 97 < 60) ? uint8_t(i * 3) : uint8_t(rng() % 16);
    const std::vector<uint8_t> bits = castlemist::cmp::compress_method0(in);
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<uint8_t> head = castlemist::cmp::decompress_method0(bits, 512);
    const auto t1 = std::chrono::steady_clock::now();
    const std::vector<uint8_t> full = castlemist::cmp::decompress_method0(bits, in.size());
    const auto t2 = std::chrono::steady_clock::now();
    CHECK_EQ(head.size(), size_t{512});
    CHECK(std::equal(head.begin(), head.end(), in.begin()));
    CHECK(full == in);
    std::printf("    prefix %lld us, full %lld us\n",
                (long long)std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count(),
                (long long)std::chrono::duration_cast<std::chrono::microseconds>(t2 - t1).count());
}

CM_TEST(model_load, header_from_prefix_matches_full) {
    // Hand-built DXT1 ATEX: 8x8, one raw mip (dataSize = 8 + 4 blocks * 8 bytes).
    std::vector<uint8_t> a = {'A', 'T', 'E', 'X', 'D', 'X', 'T', '1', 8, 0, 8, 0};
    const uint32_t dataSize = 8 + 32, flags = 0;
    for (int i = 0; i < 4; ++i) a.push_back(uint8_t(dataSize >> (8 * i)));
    for (int i = 0; i < 4; ++i) a.push_back(uint8_t(flags >> (8 * i)));
    a.resize(a.size() + 32, 0x55);
    const castlemist::atex::Texture full = castlemist::atex::parse(a.data(), a.size());
    AtexHeader h;
    CHECK(parse_atex_header(a.data(), 16, h));   // prefix only
    CHECK_EQ(h.width, full.width);
    CHECK_EQ(h.height, full.height);
    CHECK(h.fmt == full.fmt_name);
    CHECK_EQ(estimate_mip_count(h, a.size()), (int)full.mips.size());
    CHECK_EQ(estimate_mip_count(h, a.size() + 100), 2);   // 8x8 and 4x4
    h.width = 32;
    CHECK_EQ(estimate_mip_count(h, a.size() + 100), 2);   // 32x8 and 16x4
    h.height = 3;
    CHECK_EQ(estimate_mip_count(h, a.size() + 100), 0);
    std::vector<uint8_t> bad = a;
    bad[0] = 'Z';
    CHECK_FALSE(parse_atex_header(bad.data(), bad.size(), h));
}

// ---- decode_texture_capped helpers ----

CM_TEST(capped, halve_box_filters) {
    std::vector<uint8_t> in = {0,0,0,255, 255,0,0,255, 255,0,0,255, 0,0,0,255};
    std::vector<uint8_t> out;
    int ow = 0, oh = 0;
    castlemist::extract::halve_rgba(in, 2, 2, out, ow, oh);
    CHECK_EQ(ow, 1);
    CHECK_EQ(oh, 1);
    CHECK_EQ(out.size(), (size_t)4);
    CHECK_EQ((int)out[0], 128);
    CHECK_EQ((int)out[3], 255);
}

CM_TEST(capped, halve_odd_clamps) {
    std::vector<uint8_t> out;
    int ow = 0, oh = 0;
    castlemist::extract::halve_rgba(std::vector<uint8_t>(3 * 1 * 4, 7), 3, 1, out, ow, oh);
    CHECK_EQ(ow, 1);
    CHECK_EQ(oh, 1);
    CHECK_EQ(out.size(), (size_t)4);
    castlemist::extract::halve_rgba(std::vector<uint8_t>(1 * 5 * 4, 7), 1, 5, out, ow, oh);
    CHECK_EQ(ow, 1);
    CHECK_EQ(oh, 2);
    CHECK_EQ(out.size(), (size_t)8);
}

CM_TEST(capped, mips_stop_at_4x4) {
    using castlemist::extract::build_mips;
    auto m = build_mips(std::vector<uint8_t>(32 * 8 * 4, 1), 32, 8);
    CHECK_EQ(m.size(), (size_t)4);
    CHECK_EQ(m[1].size(), (size_t)(16 * 4 * 4));
    CHECK_EQ(m[2].size(), (size_t)(8 * 2 * 4));
    CHECK_EQ(m[3].size(), (size_t)(4 * 1 * 4));
    CHECK_EQ(build_mips(std::vector<uint8_t>(4 * 4 * 4, 1), 4, 4).size(), (size_t)1);
    auto s = build_mips(std::vector<uint8_t>(6 * 3 * 4, 1), 6, 3);
    CHECK_EQ(s.size(), (size_t)2);
    CHECK_EQ(s[1].size(), (size_t)(3 * 1 * 4));
    CHECK_EQ(build_mips(std::vector<uint8_t>(1 * 64 * 4, 1), 1, 64).size(), (size_t)5);
}

CM_TEST(capped, bytes_sum) {
    CappedTexture t;
    t.mips.push_back(std::vector<uint8_t>(8 * 8 * 4));
    t.mips.push_back(std::vector<uint8_t>(4 * 4 * 4));
    CHECK_EQ(t.bytes(), (size_t)320);
}

CM_TEST(capped, rejects_bad_max_size) {
    Gw2Dat dat;
    CappedTexture t;
    CHECK(!decode_texture_capped(dat, 123, 0, t));
    CHECK(t.mips.empty());
    CHECK_EQ(t.fileId, (uint32_t)123);
}

CM_TEST(capped, halve_short_input_is_safe) {
    std::vector<uint8_t> out;
    int ow = 0, oh = 0;
    castlemist::extract::halve_rgba(std::vector<uint8_t>(4, 9), 8, 8, out, ow, oh);
    CHECK_EQ(ow, 1);
    CHECK_EQ(oh, 1);
    CHECK(out == std::vector<uint8_t>(4, 0));
}

// ---- decode_texture_capped: plain-DDS fallback (ruling P9) ----

namespace {

void put_u32(std::vector<uint8_t>& f, uint32_t v) {
    for (int i = 0; i < 4; ++i) f.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

/// A legacy uncompressed A8R8G8B8 DDS (GW2's plain-DDS water bump 186359 is
/// 256x256 32-bit with mips) holding @p bgra (B, G, R, A per texel).
std::vector<uint8_t> argb32_dds(uint32_t w, uint32_t h, const std::vector<uint8_t>& bgra) {
    std::vector<uint8_t> f = {'D', 'D', 'S', ' '};
    put_u32(f, 124);
    put_u32(f, 0x0000100F);
    put_u32(f, h);
    put_u32(f, w);
    put_u32(f, w * 4);
    put_u32(f, 0);
    put_u32(f, 1);
    for (int i = 0; i < 11; ++i) put_u32(f, 0);
    put_u32(f, 32);
    put_u32(f, 0x41);   // DDPF_RGB | DDPF_ALPHAPIXELS
    put_u32(f, 0);
    put_u32(f, 32);
    put_u32(f, 0x00FF0000u);
    put_u32(f, 0x0000FF00u);
    put_u32(f, 0x000000FFu);
    put_u32(f, 0xFF000000u);
    put_u32(f, 0x1000);
    for (int i = 0; i < 4; ++i) put_u32(f, 0);
    f.insert(f.end(), bgra.begin(), bgra.end());
    return f;
}

} // namespace

CM_TEST(capped, plain_dds_decodes_to_rgba) {
    std::vector<uint8_t> bgra;
    for (int p = 0; p < 8 * 4; ++p) bgra.insert(bgra.end(), {10, 20, 30, 40});
    ModelTextureCPU t;
    CHECK(castlemist::extract::decode_dds_bytes(argb32_dds(8, 4, bgra), 41, t));
    CHECK_EQ(t.width, 8);
    CHECK_EQ(t.height, 4);
    CHECK_EQ(t.baseId, (uint32_t)42);   // MFT index -> baseId, as decode_mft_atex
    CHECK_EQ(t.fmt, std::string("DDS"));
    CHECK_EQ(t.rgba.size(), (size_t)(8 * 4 * 4));
    CHECK_EQ((int)t.rgba[0], 30);
    CHECK_EQ((int)t.rgba[1], 20);
    CHECK_EQ((int)t.rgba[2], 10);
    CHECK_EQ((int)t.rgba[3], 40);
    CHECK(!t.isNormal);
}

CM_TEST(capped, plain_dds_rejects_bcn_and_non_dds) {
    ModelTextureCPU t;
    std::vector<uint8_t> atex = {'A', 'T', 'E', 'X', 'D', 'X', 'T', '1', 4, 0, 4, 0, 0, 0, 0, 0};
    CHECK(!castlemist::extract::decode_dds_bytes(atex, 0, t));
    std::vector<uint8_t> f = argb32_dds(4, 4, std::vector<uint8_t>(4 * 4 * 4, 1));
    f[80] = 4;                                   // ddpf flags: DDPF_FOURCC
    f[84] = 'D'; f[85] = 'X'; f[86] = 'T'; f[87] = '1';
    CHECK(!castlemist::extract::decode_dds_bytes(f, 0, t));
    std::vector<uint8_t> shortF = argb32_dds(4, 4, std::vector<uint8_t>(10, 1));
    CHECK(!castlemist::extract::decode_dds_bytes(shortF, 0, t));
    CHECK(!castlemist::extract::decode_dds_bytes({}, 0, t));
}

// The panel shows the whole name (meshLabel) while meshName is still its cut-off form; a mesh
// Castlemist made (only meshName) or renamed (the ripper's "Body") shows meshName (GV3 item 3).
CM_TEST(model_load, shown_mesh_name_is_the_label_only_while_it_is_the_files_name) {
    ModelMeshCPU m;
    CHECK(shown_mesh_name(m).empty());
    m.meshName = "rig";
    m.meshLabel = "rig  shield01";
    CHECK_EQ(shown_mesh_name(m), std::string("rig  shield01"));
    m.meshName = "wing";
    m.meshLabel = "wing01";
    CHECK_EQ(shown_mesh_name(m), std::string("wing01"));
    m.meshName.clear();
    m.meshLabel = " brandedchar";
    CHECK_EQ(shown_mesh_name(m), std::string(" brandedchar"));
    m.meshName = "Body";  // renamed by the ripper; the file's label no longer applies
    m.meshLabel = "cat body   p";
    CHECK_EQ(shown_mesh_name(m), std::string("Body"));
    m.meshName = "cloth";  // made by Castlemist
    m.meshLabel.clear();
    CHECK_EQ(shown_mesh_name(m), std::string("cloth"));
}
