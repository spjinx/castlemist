/// @file
/// @brief Token64 names: labelName64 (the engine's whole name, for labels) beside
///        detokenizeName64 (the cut-off key that texture roles, the sound and effect
///        exports and the glTF node names keep; GV3 item 3).
///
/// The raw tokens are the examples of a token census,
/// read from the retail archive on 2026-12-15; the dat suite finds the mesh names
/// in their models again) and rustbrowser's own decoder tests (EXT1 §4.2). Data-free.

#include "test_framework.h"

#include "castlemist/native/gw2model_types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

using castlemist::model::detokenizeName64;
using castlemist::model::labelName64;
using castlemist::model::tokenizeBoneName;

namespace {

struct Example {
    uint64_t token;
    const char* cut;    // detokenizeName64, as the census found it ("Current")
    const char* whole;  // labelName64 (the census's "Engine-style", · as a space)
};

// GV2 census §A "Examples": fileId, field.
constexpr Example kCensus[] = {
    {0x0905032148E0C840ull, "", " brandedchar"},       // 14182 meshName
    {0x02B8000658F85DECull, "lowpoly", "lowpoly   ne"},  // 14224 meshName
    {0x09567963E0044CADull, "mesh", "mesh polysur"},     // 14434 meshName
    {0x0300AC498015502Bull, "katja", "katja file f"},    // 15985 meshName
    {0x001589302459BD83ull, "closer", "closer file"},    // 16056 meshName
    {0x080000C91E205023ull, "cat", "cat body   p"},      // 22821 meshName
    {0x1011854A26001D32ull, "rig", "rig  shield01"},     // 44165 meshName
    {0x03B92793CC044CADull, "mesh", "mesh forging"},     // 44420 meshName
    {0x044CAD00008A14B4ull, "teeth", "teeth   mesh"},    // 49727 meshName
    {0x0049EF2008C2A513ull, "shield", "shield door"},    // 56463 meshName
    {0x0002490A01248500ull, "", " hair hair"},           // 104635 meshName
    {0x100008995A092428ull, "hair", "hair mesh01"},      // 1725318 meshName
    {0x000305A01816C9EEull, "normal", "normal tex"},     // 13377 texture.token
    {0x0060B40167531924ull, "diffuse", "diffuse tex"},   // 13377 texture.token
    {0x000000C16805CC2Dull, "mask", "mask tex"},         // 14163 texture.token
    {0x0060B400A55A48B0ull, "perturb", "perturb tex"},   // 14163 texture.token
    {0x0000182D018011EDull, "mod", "mod x tex"},         // 16096 texture.token
    {0x0000182D00C08CA4ull, "decal", "decal tex"},       // 18032 texture.token
    {0x000305A01890D0A4ull, "detail", "detail tex"},     // 515752 texture.token
    {0x02D0100B5816C9EEull, "normalmap", "normalmap te"},  // 1601542 texture.token
    {0x005025401816C9EEull, "normal", "normal heat"},    // 2313840 texture.token
    {0x0041810167531924ull, "diffuse", "diffuse alp"},   // 2503034 texture.token
    {0x00000000018011EDull, "mod", "mod x"},             // 16091 GRMT.texTokens
    {0x00000B985A029C85ull, "edge", "edge mask"},        // 157370 GRMT.texTokens
    {0x000001048AC23828ull, "handler", "handler a"},     // 81735 AMSP.HandlerData.name
    {0x00000005281C581Aull, "z", "z vxatt"},             // 88240 AMSP.MetaSoundData.name
    {0x000000302904C873ull, "script", "script f"},       // 13524 AMSP.ScriptRefData.name
    {0x00080002275820F1ull, "qghpush", "qghpush   b"},   // 13359 AMSP.TriggerKeyData.name
};

// detokenizeName64's result from labelName64's: up to the first space, no digit suffix.
std::string cut_form(std::string label) {
    label = label.substr(0, label.find(' '));
    while (!label.empty() && label.back() >= '0' && label.back() <= '9') label.pop_back();
    return label;
}

} // namespace

CM_TEST(token64, label_decodes_the_census_examples_whole) {
    for (const Example& e : kCensus) {
        CHECK_EQ(labelName64(e.token), std::string(e.whole));
        CHECK_EQ(detokenizeName64(e.token), std::string(e.cut));  // unchanged: the cut-off key
    }
}

// rustbrowser's decoder tests (formats/material.rs:448-456), which print a 0 group as
// '_' where the engine prints a space: mod2x, spine02 and bump.
CM_TEST(token64, label_matches_rustbrowsers_independent_examples) {
    CHECK_EQ(labelName64(0x18011EDull), std::string("mod x"));
    CHECK_EQ(labelName64(0x2000000000572613ull), std::string("spine02"));
    CHECK_EQ(labelName64(0x836A2ull), std::string("bump"));
    CHECK_EQ(detokenizeName64(0x18011EDull), std::string("mod"));
    CHECK_EQ(detokenizeName64(0x2000000000572613ull), std::string("spine"));
}

CM_TEST(token64, label_of_padding_and_suffix_alone) {
    CHECK_EQ(labelName64(0), std::string());
    CHECK_EQ(labelName64(1ull << 60), std::string("01"));
    CHECK_EQ(labelName64(15ull << 60), std::string("15"));
    CHECK_EQ(labelName64((10ull << 60) | 1), std::string("a10"));
    // Groups 27..31 never occur in the archive; they are skipped, as detokenizeName64 skips them.
    CHECK_EQ(labelName64(1ull | (27ull << 5) | (2ull << 10)), std::string("ab"));
    CHECK_EQ(detokenizeName64(1ull | (27ull << 5) | (2ull << 10)), std::string("ab"));
}

// What the encoder makes of a name, decoded whole: a non-letter is a space, two trailing
// digits come back (01..15 exactly, EXT1 §4.2), a single trailing digit is lost.
CM_TEST(token64, label_of_encoded_names) {
    CHECK_EQ(labelName64(tokenizeBoneName("mod2x")), std::string("mod x"));
    CHECK_EQ(labelName64(tokenizeBoneName("ugmrun____f")), std::string("ugmrun    f"));
    CHECK_EQ(labelName64(tokenizeBoneName("Wing01")), std::string("wing01"));
    CHECK_EQ(labelName64(tokenizeBoneName("Wing15")), std::string("wing15"));
    CHECK_EQ(labelName64(tokenizeBoneName("Spine2")), std::string("spine"));
    CHECK_EQ(labelName64(tokenizeBoneName("hull_plank")), std::string("hull plank"));
    CHECK_EQ(detokenizeName64(tokenizeBoneName("hull_plank")), std::string("hull"));
}

// detokenizeName64 is labelName64 cut at its first space, without the suffix, for any
// token: the callers that keep the old key and those that take the label read one name.
CM_TEST(token64, cut_off_key_is_the_label_up_to_its_first_space) {
    uint64_t x = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 20000; ++i) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        // Every other token draws its groups from 0..3 and 25..28, so zeros, groups past 26
        // and runs of padding are common.
        uint64_t t = x;
        if (i & 1) {
            t &= 0xF000000000000000ull;
            for (int g = 0; g < 12; ++g) {
                const uint64_t v = (x >> (g * 3)) & 7;
                t |= (v < 4 ? v : v + 21) << (g * 5);
            }
        }
        const std::string label = labelName64(t);
        CHECK_EQ(detokenizeName64(t), cut_form(label));
        CHECK(label.empty() || label.back() != ' ');
    }
}

// A rigid detail with a null binding takes the bone of the piece it sits on (17582's food on its
// tray), and only then: every other case keeps the stored token.
CM_TEST(token64, null_binding_of_a_rigid_detail_takes_its_parents_bone) {
    using castlemist::model::bindingToken;
    using castlemist::model::Mesh;
    const uint64_t tray = tokenizeBoneName("Tray");
    const auto make = [](uint64_t name, uint64_t bone, float half) {
        Mesh m;
        m.meshToken = name;
        m.boneBindings = {bone};
        m.materialIndex = 3;
        for (int k = 0; k < 3; ++k) m.minB[k] = -half, m.maxB[k] = half;
        return m;
    };
    const Mesh parent = make(tray, tray, 10), food = make(tokenizeBoneName("TraySnack"), 0, 5);
    const auto bone = [](const Mesh& m, std::vector<Mesh> rest) {
        rest.push_back(m);
        return bindingToken(m, 0, rest);
    };
    CHECK_EQ(bone(food, {parent}), tray);
    CHECK_EQ(bone(food, {}), uint64_t(0));
    CHECK_EQ(bone(parent, {food}), tray);   // a stored binding stays

    const auto detail = [&](auto change) { Mesh m = food; change(m); return bone(m, {parent}); };
    CHECK_EQ(detail([](Mesh& m) { m.maxB[1] = 11; }), uint64_t(0));          // reaches outside
    CHECK_EQ(detail([](Mesh& m) { m.materialIndex = 4; }), uint64_t(0));
    CHECK_EQ(detail([](Mesh& m) { m.fvf = 0x6; }), uint64_t(0));             // skinned
    CHECK_EQ(detail([](Mesh& m) { m.meshToken = tokenizeBoneName("Snack"); }), uint64_t(0));
    CHECK_EQ(detail([](Mesh& m) { m.meshToken = 0; }), uint64_t(0));
    CHECK_EQ(detail([](Mesh& m) { m.boneBindings = {0, 0}; }), uint64_t(0));
    const auto holder = [&](auto change) { Mesh m = parent; change(m); return bone(food, {m}); };
    CHECK_EQ(holder([](Mesh& m) { m.flags = 0x4; }), uint64_t(0));           // a LOD stand-in
    CHECK_EQ(holder([](Mesh& m) { m.fvf = 0x6; }), uint64_t(0));
    CHECK_EQ(holder([](Mesh& m) { m.boneBindings = {tokenizeBoneName("Hand")}; }), uint64_t(0));

    // Two pieces that both fit but name different bones: null, as stored.
    const uint64_t shorter = tokenizeBoneName("Tra");
    CHECK_EQ(bone(food, {parent, make(shorter, shorter, 10)}), uint64_t(0));
}

// A far copy the file does not mark: "lod" in the name or the bone, a far copy's material, and
// another ordinary mesh. Every condition alone is not enough.
CM_TEST(token64, far_copies_without_a_mark_are_known_by_name_material_and_company) {
    using castlemist::model::GeosetRaw;
    using castlemist::model::Material;
    using castlemist::model::Mesh;
    using castlemist::model::kFarCopyByName;
    using castlemist::model::nameSaysLod;
    CHECK(nameSaysLod(tokenizeBoneName("lod")));
    CHECK(nameSaysLod(tokenizeBoneName("LOD01")));
    CHECK(nameSaysLod(tokenizeBoneName("baselod")));
    CHECK(nameSaysLod(tokenizeBoneName("lodgood")));
    CHECK(nameSaysLod(tokenizeBoneName("lodgelod")));
    CHECK_FALSE(nameSaysLod(tokenizeBoneName("lodge")));
    CHECK_FALSE(nameSaysLod(tokenizeBoneName("huntlodge")));
    CHECK_FALSE(nameSaysLod(tokenizeBoneName("airshiplow")));
    CHECK_FALSE(nameSaysLod(0));

    std::vector<Material> mats(3);
    mats[0].index = 0, mats[0].materialFile = 4711;
    mats[1].index = 2, mats[1].materialFile = 27352;   // slot 2: the list skips slot 1
    mats[2].index = 5, mats[2].materialFile = 2597500;
    const auto flags = [&](auto kind, std::vector<std::array<uint64_t, 4>> rows) {   // name, bone, slot, flags
        using M = decltype(kind);
        std::vector<M> meshes;
        for (const auto& r : rows) {
            M m;
            m.meshToken = r[0], m.visBone = r[1], m.materialIndex = uint32_t(r[2]), m.flags = uint32_t(r[3]);
            m.indices = {0, 1, 2};
            meshes.push_back(m);
        }
        castlemist::model::markNamedFarCopies(meshes, mats);
        std::vector<uint32_t> out;
        for (const M& m : meshes) out.push_back(m.flags);
        return out;
    };
    using Flags = std::vector<uint32_t>;
    constexpr uint32_t kFour = kFarCopyByName | 0x4u, kOne = kFarCopyByName | 0x1u;
    const uint64_t lod = tokenizeBoneName("lod"), lodge = tokenizeBoneName("lodge"), body = tokenizeBoneName("body");
    const std::array<uint64_t, 4> plain{body, 0, 0, 0};
    const auto both = [&](std::vector<std::array<uint64_t, 4>> rows, const Flags& want) {
        CHECK(flags(Mesh{}, rows) == want);
        CHECK(flags(GeosetRaw{}, rows) == want);   // what Game 1:1 reads
    };
    both({plain, {lod, 0, 2, 0}}, {0, kFour});
    both({plain, {body, lod, 5, 0}}, {0, kFour});                  // the bone says it
    both({plain, {lod, 0, 2, 0x80}}, {0, kFour | 0x80});           // other flags stay
    both({plain, {lodge, lodge, 2, 0}}, {0, 0});                   // a house
    both({plain, {lod, 0, 0, 0}}, {0, 0});                         // an ordinary material
    both({plain, {lod, 0, 1, 0}}, {0, 0});                         // no material
    both({plain, {body, 0, 2, 0}}, {0, 0});                        // the material alone
    both({{lod, lod, 2, 0}}, {0});                                 // the only mesh of the model
    both({{lod, 0, 2, 0}, {lod, 0, 5, 0}}, {0, 0});                // only copies
    both({{body, 0, 1, 0}, {lod, 0, 2, 0}}, {0, 0});               // beside an editor's helper without a material
    both({{body, 0, 0, 4}, {lod, 0, 2, 0}}, {4, 0});               // beside a marked copy only
    both({plain, {lod, 0, 2, 4}, {lod, 0, 2, 0}}, {0, 4, kFour});
    both({plain, {lod, 0, 2, 1}, {lod, 0, 2, 0}}, {0, 1, kOne});   // one level with the marked one
    both({plain, {lod, 0, 2, 1}, {lod, 0, 2, 4}, {lod, 0, 2, 0}}, {0, 1, 4, kFour});
    both({}, {});
}
