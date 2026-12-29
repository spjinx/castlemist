---
id: gw2-uniform-hash
type: research
title: "gw2-uniform-hash"
topics:
  - materials-shaders
  - tooling
confidence: unassessed
validation: unassessed
provenance:
  - legacy research note (pre-vault); sources stated in the body
implementation: []
samples: []
name: gw2-uniform-hash
description: GW2/bgfx uniform-name hash is Murmur2A seed0 (IDA-verified); MODL constant names are base-23 tokens; the token inside the AMAT is neither, still open
metadata: 
  node_type: memory
  type: project
  originSessionId: de0675a5-d656-4555-bbca-555b6abed976
---

> **Addresses here are from an older build and no longer resolve (checked 2026-08-16).**
> The findings stand; current symbols are in [[gw2-chatlink-token-hash-map]]
> (`Token_Decode32` @ `0x140E46CF0`, `HashMurmur2A_Add/End` @ `0x140C1A2F0`/`0x140C1C880`).
>
> **One addition:** Token.cpp has a **second, 64-bit scheme** this note does not cover:
> `Token_Decode64`, 5 bits per character over the low 60 bits plus a 2-digit suffix from
> the top nibble. That is the `token64` in `ModelTextureDataV65`, recorded below as
> "per-texture asset id, NOT a role name". It *is* decodable, just not with base-23.

## Uniform-name hash: Murmur2A, seed 0 (IDA-verified 2026-07-12)

The bgfx uniform-name hash is `bx::HashMurmur2A` with seed 0, proven at instruction level (Gw2-64-disable-aslr.exe
@0x140000000).

- `sub_140C167D0` (add) + `sub_140C18D60` (end). `m` = `1540483477` = `0x5BD1E995`, `r=24`; per 4-byte block
  `mmix(h,k)= k*=m;k^=k>>24;k*=m;h*=m;h^=k`; finalize `mmix(h,tail);mmix(h,size);h^=h>>13;h*=m;h^=h>>15`. State
  {m_hash@+0, m_size@+4, m_tail@+8, m_count@+12}; the caller zeroes m_hash → **seed=0**. Matches bx
  `include/bx/inline/hash.inl`. It is the **streaming "2A"** variant (Murmur3 and one-shot were tried and are wrong).
- The same pair computes the DXBC content hash (shader identity, `*(a1+164)`, the "Hash %u" in create() errors).
- `sub_140B5AD60` (= bgfx `ShaderD3D11::create`, renderer_d3d11.cpp:4546/4556/4561): a uniform that is not predefined
  (`sub_140B6C830` returns 12) and not a sampler (`type & 0x20`) is looked up by `Murmur2A(name,seed0)` in a registry at
  `qword_1427A06F8+8720208` (open-addressed, bucket = `(-1615*((u16)((99338871*hash)>>16)>>3)) & 0xFFF`, linear probe, key =
  the 32-bit hash) to get its HANDLE.

**The 12 stock bgfx predefined uniforms** (table `off_142540980`, classifier `sub_140B6C830`): `u_viewRect, u_viewTexel,
u_view, u_invView, u_proj, u_invProj, u_viewProj, u_invViewProj, u_model, u_modelView, u_modelViewProj, u_alphaRef4`. GW2's
own (`World`, `ViewProjection`, `WorldView`, `CameraPosition`, `shRed/Green/Blue`, `shSun*`, `grbones`, `SubmodelId`,
`TexTransform*`, `LightBuffer`, material params) are plain USER uniforms, set by name each draw. That is WHY castlemist can
fill them by name. Vertex-attribute (bgfx Attrib) table = `unk_142541A70` (18 entries), classifier `sub_140B66720`.

## Token32 = base-23 packed lowercase string, NOT a hash (2026-07-12)

`sub_140E3B360` = `Token::Decode` (Arena/Services/Token/Token.cpp:30): `v = (token - 0x30000000) mod 2^32;
while(v){ out += ALPHA[v % 23]; v /= 23; }` with **ALPHA = `"abcdefghiklmnopvrstuwxy"`** (23 chars, @0x1420741f8; no j/q/z,
order ...o,p,v,r,s,t,u,w,x,y). Verified: quality token 805394902 → `"high"` (technique quality
'u'ltra/'h'igh/'m'edium/'l'ow, selector `sub_140BFBFD0` BgfxShader.cpp; pass build `sub_140BFC1D0`).

**Material constants bind by name.** MODL `ModelConstantDataV65 = { name(token32), value(float4), constantFlags(dword) }`:
`name` decodes to the lowercase uniform name; write the value at that uniform's regIndex byte offset. No hash (crc/fnv/murmur3 were tried), no pairing by
position. Verified on MODL 143917 (all 5 materials, every constant): `0xBEF8FD7F→gloover 0x3F45CA1E→gloptrb
0x54731015→glofade 0x303C46F3→envcp 0x304F2815→blint`; its sci-fi material adds `slscale slscrol holosp holop blend
holoclr(=0.53,0.19,1.0 purple) opacity`. `constantFlags`: seen 2 (normal) and 4 (envcp: env/color?); meaning TBD.
`matConstLinks[]` (ModelMatConstLinkV65) is separate (likely animated/linked consts).

**Engine-global shader params use it too (2026-07-31).** `sub_140AB13E0(token32, float4)` = `GrSetGlobalParam`, a registry in
`BgfxDdi.cpp` at `qword_1426A6100 + 1363456` (find `sub_1409AC8F0`, insert `sub_140B01C50`). Every engine-param name is **≤7
lowercase chars**, a namespace apart from the PascalCase uniform names (so hashing `BacklightColor` etc. never matches).
Verified: `0x8D43A284`→`grblcol`, `0xC04DF0F8`→`grbldir` (backlight colour/direction, set from the mapc `env` chunk by
`EnvContext.cpp` `sub_140C407C0`, overridden with constants by the paper-doll widgets, see [[gw2-preview-render]]),
`0x3482C79B`→`grblsm`, `0x3D55A0CC`→`grblsmb`, `0x368C09EC`→`grsmbs`.

**Not this scheme:** `AmatShaderConstantV*.token` inside the AMAT decodes to garbage (1304194173→"ddismid"): a DIFFERENT id
(likely AMAT-baked defaults / variant key), not needed for binding.

In castlemist: `decode_token()` + `bind_consts`. The first decoder (5-bit, GW2_MATDBG) was wrong: 0x894bbfd5 is "addnscl",
not "intmodx".

## TEXTURE→SAMPLER binding (2026-07-12)

`AmatShaderBinary.samplers[]` = `AmatSamplerConstantV1 { token(qword, =0/unused here), stateIndex, textureIndex,
textureSlot }`. Bind MODL `material.textures[textureIndex]` to sampler **stage = textureSlot** (0-6 / 13/14/15 here; matches
the names ss0/gSs1/gSs2/ss3/gSs4/gSs5/gSs6/gSs13/gSs14/ss15; 'g' = engine-global sampler).

State = `BGFX.samplers[stateIndex].state` (`AmatSamplerStateV1{state}`), a bgfx dword: bits 0-1 U-wrap, 2-3 V-wrap
[1=mirror 2=clamp 3=border], bit6 MIN_point, bit8 MAG_point, bit10 MIP_point, bit16 compare; 0 = repeat+linear.

`textureIndex >= material.textures.size()` (e.g. 33/34/37) = GLOBAL engine texture (light buffer/env cube/shadow) → offline
stand-in. `ModelTextureDataV65 = { filename(fileId), textureFlags, token(token64, per-texture asset id, NOT a role name),
blitId, uvAnimId, uvPSInputIndex(byte = which UV/TEXCOORD set the PS samples it with) }`. Verified on AMAT 19896: color PS
binds slots 0-6 (material, repeat+linear) + 13/14/15 (globals, clamp).

## The model render pipeline (IDA + dat, 2026-07-12)

1. MODL `ModelPermutationData.materials[]` → ModelMaterialData{ filename(fileId→AMAT at that texture's baseId−1),
   materialId, materialFlags, sortOrder, textures[], constants[], texTransforms[], matConstLinks[] }.
2. AMAT = GRMT (meta) + BGFX{ shaders[], samplers[](states), techniques[] }.
3. Technique by quality Token (vs GR_SHADER_QUALITIES) → pass → effect by shaderPassFlags(1=opaque)/renderState(blend) →
   pixelShaderIndex + vertexShaderVariants[variant].vertexShaderIndex.
4. Shader blob = DXBC + uniform table{name,type,regIndex=BYTE offset,regCount}.
5. Uniforms: 12 stock ones automatic; engine ones by name each draw; material params from the MODL constants (above).
6. Textures: per PS sampler, as above.
7. Skinning, as claimed then: the engine skins on the CPU first and the material VS take already-skinned
   POSITION/NORMAL/TANGENT/BITANGENT/TEXCOORD, no bone uniform. ⚠ **Contradicted later:** `map-game-look-plan.md` §8 found
   a skinned VS variant with `grbones`.

**AMAT 19896** (gw2_parse_packfile index=19896): PF v5 → GRMT v6 (texCount 7, texArrayRange 2, sortOrder 1) + BGFX v1 {
shaders[141] (AmatShaderV1: isPixelShader flag + dx11Shader AmatShaderBinaryV1{ data=bgfx blob,
constants[AmatShaderConstantV1{token}], samplers }), samplers[18], techniques[3] (AmatTechniqueV1{quality,
passes[AmatPassV1{effects[15] AmatEffectV1}]}) }.
