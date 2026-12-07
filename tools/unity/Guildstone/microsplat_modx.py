"""GW2 modx (brightness / saturation / wet reflection) on Guildstone's MicroSplat terrain (2026-11-25).

1. `python microsplat_modx.py mosaic <terrain-splats out dir> <out png>`
   joins the export's modx_t<cx>_<cy>.png tiles into one map-wide image (top row = north, 4096 x 4096 so Unity
   block-compresses it; import linear, clamp, mips, crunched DXT1).
2. `python microsplat_modx.py patch <MicroSplat.shader>`
   adds _GW2Modx / _GW2WetCube / _GW2ModxRect / _GW2ModxStrength / _GW2WetStrength to MicroSplat's GENERATED shader
   (after every DoDebugOutput(l)). Re-run after any MicroSplat recompile: the generator overwrites the file.

Material (Guildstone): _GW2ModxRect = (-36864*0.0254 - 39.35, -36864*0.0254, 1/(76800*0.0254), 1/(73728*0.0254))
(Syntri's map rect in Guildstone world X/Z), _GW2WetCube = FX/syntri_sky_reflection.cubemap, strength 1, wet 0.4;
then JBooth.MicroSplat.MicroSplatTerrain.SyncAll().
"""
import glob, re, sys

def mosaic(src, out, T=128, CX=25, CY=24, size=4096):
    import numpy as np
    from PIL import Image
    mos = np.full((CY * T, CX * T, 3), 128, np.uint8)            # row 0 = north
    for f in glob.glob(src.rstrip('/') +'/modx_t*.png'):
        cx0, cy0 = map(int, re.findall(r'modx_t(\d+)_(\d+)', f)[0])
        im = np.array(Image.open(f).convert('RGB'))[::-1]        # export rows run south -> north
        A = im.shape[0]; h = min(A, (CY - cy0) * T); w = min(A, (CX - cx0) * T)
        mos[cy0 * T:cy0 * T + h, cx0 * T:cx0 * T + w] = im[:h, :w]
    Image.fromarray(mos).resize((size, size), Image.BICUBIC).save(out)

PROPS = '''            // castlemist modx (2026-11-25)
            _GW2Modx ("GW2 modx (R brightness, G saturation / wet, B rim)", 2D) = "grey" {}
            _GW2WetCube ("GW2 wet reflection cube", Cube) = "black" {}
            _GW2ModxRect ("GW2 modx rect (x0, z0, 1/width, 1/depth)", Vector) = (0, 0, 0, 0)
            _GW2ModxStrength ("GW2 modx strength", Range(0, 1)) = 0
            _GW2WetStrength ("GW2 wet reflection strength", Range(0, 2)) = 1
            _GW2WetBump ("GW2 wet ground normal-map amount", Range(0, 1)) = 0.85'''
DECL = '      Texture2D _GW2Modx; TextureCube _GW2WetCube; float4 _GW2ModxRect; half _GW2ModxStrength, _GW2WetStrength, _GW2WetBump;   // castlemist modx'
BLOCK = '''
        // castlemist modx (2026-11-25): GW2's per-chunk modx page, as one world-space map texture. GW2 (terrain_blend):
        // colour = 2R x (lum + (c - lum) x 2G) in gamma space; then lerp(lit, sky cube, saturate(1 - N.V) x wet),
        // wet = saturate((G - 0.5) x 2). The scene has no reflection probe, so the cube is the sky's own.
        {
           float2 gmuv = (d.worldSpacePosition.xz - _GW2ModxRect.xy) * _GW2ModxRect.zw;
           if (_GW2ModxStrength > 0 && gmuv.x > 0 && gmuv.y > 0 && gmuv.x < 1 && gmuv.y < 1)
           {
              half3 mx = lerp(half3(0.5, 0.5, 0.5), _GW2Modx.Sample(shared_linear_clamp_sampler, gmuv).rgb, _GW2ModxStrength);
              half3 ag = LinearToGammaSpace(max(l.Albedo, 0));
              half lum = dot(ag, half3(0.30, 0.59, 0.11));
              ag = 2 * mx.r * (lum + (ag - lum) * (2 * mx.g));
              l.Albedo = GammaToLinearSpace(saturate(ag));
              #if !defined(UNITY_PASS_SHADOWCASTER) && !defined(UNITY_PASS_META)
                 half wet = saturate((mx.g - 0.5) * 2) * _GW2WetStrength;
                 float3 gV = normalize(d.worldSpaceViewDir), gN = normalize(lerp(normalize(d.worldSpaceNormal), normalize(TangentToWorldSpace(d, l.Normal)), _GW2WetBump));
                 half gfr = saturate(1 - dot(gN, gV)); half gk = saturate(wet * (0.5 + 0.5 * gfr));   // 2026-11-25: mild angle dependence (user: full fresnel swung with the camera)
                 l.Albedo *= 1 - saturate((mx.g - 0.5) * 2) * 0.3;   // wet ground darkens the same from every angle
                 #if defined(UNITY_PASS_FORWARDBASE) || defined(UNITY_PASS_DEFERRED)
                    l.Emission += _GW2WetCube.SampleLevel(shared_linear_clamp_sampler, reflect(-gV, gN), 1).rgb * gk;
                 #endif
              #endif
           }
        }'''

def patch(p):
    s = open(p, encoding='utf-8').read()
    if 'castlemist modx' in s: print('already patched'); return
    anchor = '            [HideInInspector] _Control0 ("Control0", 2D) = "red" {}'
    assert s.count(anchor) == 1
    s = s.replace(anchor, anchor + '\n' + PROPS)
    d = '      TEXTURE2D(_Control0);'
    assert s.count(d) >= 1
    s = s.replace(d, d + '\n' + DECL)   # TEXTURECUBE is not defined in every pass: plain HLSL types
    b = '        DoDebugOutput(l);'
    assert s.count(b) >= 1
    s = s.replace(b, b + BLOCK)
    open(p, 'w', encoding='utf-8').write(s); print('patched')

if __name__ == '__main__':
    if sys.argv[1] == 'mosaic': mosaic(sys.argv[2], sys.argv[3])
    elif sys.argv[1] == 'patch': patch(sys.argv[2])
