#!/usr/bin/env python3
"""Fail on any Castlemist shader pass that can use more textures than Unity allows (64).

Unity 2022.3 loads a compiled variant with more than 64 textures from its shader cache without a program, only warns
("uses 65 texture parameters, more than the 64 supported by the current graphics device"), and crashes when the variant
is drawn: the first import works, the next start of the project does not (2026-12-30, 0.6.3's Castlemist/GW2: 64 without
shadows, 65 with them, 66 with lightmaps). A feature behind a uniform branch counts even when it is off.

Per CGPROGRAM / HLSLPROGRAM pass, counted from the source, so the number is the most a variant can reach:

  own     every texture declared in the pass, its CGINCLUDE block and its includes beside the shader;
  engine  what Unity adds: a ForwardBase or surface pass 7 (shadow map, lightmap, its direction, shadow mask, two
          reflection probes, probe volume), a ForwardAdd pass 4 (shadow map, two light textures, shadow mask),
          a ShadowCaster pass 1 (dither); any other pass with Unity's lighting includes 3 (the probes);
  LV      VRC Light Volumes 3.x, when included: 4.

usage: check_shader_textures.py [--all] [dir-or-file ...]   (default: the tools/unity folder this script sits in)
prints the passes from 48 textures up (--all: every pass); exit 0 = all within the limit, 1 = passes over it listed.
"""
import os
import re
import sys

LIMIT, NEAR = 64, 48
LIGHT_VOLUMES = 4
BLOCK = re.compile(r"(?:CGPROGRAM|HLSLPROGRAM)(.*?)(?:ENDCG|ENDHLSL)", re.S)
SHARED = re.compile(r"(?:CGINCLUDE|HLSLINCLUDE)(.*?)(?:ENDCG|ENDHLSL)", re.S)
INCLUDE = re.compile(r'#\s*include\s+"([^"]+)"')
MACRO = re.compile(r"^(?!\s*#).*?\bUNITY_DECLARE_\w+\s*\(\s*(\w+)", re.M)
PLAIN = re.compile(r"(?<![\w(#])(?:sampler(?:1D|2D|3D|CUBE|2DArray|CUBEArray)?(?:_half|_float)?"
                   r"|(?:RW)?Texture(?:1D|2D|3D|Cube)(?:Array|MS)?(?:\s*<[^>]*>)?)\s+([A-Za-z_][\w\s,]*);")


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def gather(text, base_dir, seen):
    """`text` with the includes that lie beside it; Unity's own and other packages' stay out (counted as engine / LV)."""
    out = [text]
    for inc in INCLUDE.findall(text):
        p = os.path.normpath(os.path.join(base_dir, inc))
        if p in seen or not os.path.isfile(p):
            continue
        seen.add(p)
        with open(p, encoding="utf-8", errors="replace") as f:
            out.append(gather(strip_comments(f.read()), os.path.dirname(p), seen))
    return "\n".join(out)


def textures(code):
    names = set(MACRO.findall(code))
    for group in PLAIN.findall(code):
        names.update(n.strip() for n in group.split(","))
    return names


def engine(code):
    if re.search(r"#pragma\s+(surface\b|multi_compile_fwdbase)", code):
        return 7
    if re.search(r"#pragma\s+multi_compile_fwdadd", code):
        return 4
    if re.search(r"#pragma\s+multi_compile_shadowcaster", code):
        return 1
    lit = re.search(r'#\s*include\s+"(UnityPBSLighting|UnityGlobalIllumination|UnityImageBasedLighting|Lighting|AutoLight)\.cginc"', code)
    return 3 if lit else 0


def count(path):
    """[(pass name, own, engine, light volumes)] of one .shader file."""
    with open(path, encoding="utf-8", errors="replace") as f:
        src = strip_comments(f.read())
    shared, base, rows = "\n".join(SHARED.findall(src)), os.path.dirname(os.path.abspath(path)), []
    for i, m in enumerate(BLOCK.finditer(src)):
        code = gather(shared + "\n" + m.group(1), base, set())
        names = re.findall(r'"LightMode"\s*=\s*"(\w+)"', src[src.rfind("Pass", 0, m.start()):m.start()])
        lv = LIGHT_VOLUMES if "red.sim.lightvolumes/" in code else 0
        rows.append((names[0] if names else f"pass {i}", len(textures(code)), engine(code), lv))
    return rows


def main(argv):
    show_all = "--all" in argv
    files = []
    for root in [a for a in argv if a != "--all"] or [os.path.dirname(os.path.abspath(__file__))]:
        if os.path.isfile(root):
            files.append(root)
        for d, _, names in os.walk(root):
            files += [os.path.join(d, n) for n in names if n.endswith(".shader")]
    if not files:
        print("no shaders found")
        return 1
    over = 0
    for path in sorted(files):
        for name, own, eng, lv in count(path):
            total = own + eng + lv
            over += total > LIMIT
            if show_all or total >= NEAR:
                print(f"{'OVER' if total > LIMIT else 'ok  '} {total:3} of {LIMIT} (own {own}, engine {eng}, light volumes {lv})"
                      f"  {os.path.basename(path)}: {name}")
    print(f"FAIL {over} pass(es) over the limit" if over else f"OK shader textures ({len(files)} shaders)")
    return 1 if over else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
