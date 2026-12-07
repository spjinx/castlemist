#!/usr/bin/env python3
"""Fail on any hand-written Castlemist shader pass that is not single-pass instanced stereo (VR) safe.

VRChat renders PC and Quest VR with single-pass instanced stereo: both eyes draw in one instanced call, so
every vertex/fragment pass must carry the eye through the instance id. A pass without these macros draws in
one eye only (or with the wrong eye's matrices / screen textures). Per CGPROGRAM / HLSLPROGRAM pass with a
`#pragma vertex` and `#pragma fragment` (surface shaders are skipped: Unity generates their stereo code):

  - the vertex input struct has UNITY_VERTEX_INPUT_INSTANCE_ID (UnityCG's appdata_* already do);
  - the vertex output struct has UNITY_VERTEX_OUTPUT_STEREO;
  - the vertex entry (or a function it calls) runs UNITY_SETUP_INSTANCE_ID and
    UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO; for a tessellated pass, the domain entry's call chain counts;
  - the fragment entry (or a function it calls) runs UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX;
  - screen textures (the camera depth, GrabPass targets) are declared with UNITY_DECLARE_DEPTH_TEXTURE /
    UNITY_DECLARE_SCREENSPACE_TEXTURE, never as a plain sampler2D (in stereo they are texture arrays).

Includes are followed when they resolve next to the shader (Unity's own includes are skipped).

usage: check_shader_stereo.py [dir-or-file ...]   (default: the tools/unity folder this script sits in)
exit 0 = all passes clean, 1 = problems listed.
"""
import os
import re
import sys

BUILTIN_INPUTS = {"appdata_base", "appdata_tan", "appdata_full", "appdata_img"}
BLOCK = re.compile(r"(CGPROGRAM|HLSLPROGRAM)(.*?)(ENDCG|ENDHLSL)", re.S)
# 2026-11-18: a shader's CGINCLUDE / HLSLINCLUDE block is compiled into each of its program blocks (Unity's rule), so
# its structs and helper functions count; without it a pass whose stereo code sits there was reported as missing it.
SHARED = re.compile(r"(CGINCLUDE|HLSLINCLUDE)(.*?)(ENDCG|ENDHLSL)", re.S)
INCLUDE = re.compile(r'#include\s+"([^"]+)"')
CALL = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
SCREEN_SAMPLER = re.compile(r"\bsampler2D\s+(_CameraDepthTexture|_CameraDepthNormalsTexture|_GrabTexture|_CameraOpaqueTexture)\b")


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def gather(text, base_dir, seen):
    out = [text]
    for inc in INCLUDE.findall(text):
        p = os.path.normpath(os.path.join(base_dir, inc))
        if p in seen or not os.path.isfile(p):
            continue
        seen.add(p)
        with open(p, encoding="utf-8", errors="replace") as f:
            out.append(gather(strip_comments(f.read()), os.path.dirname(p), seen))
    return "\n".join(out)


def func_body(text, name):
    """The body of the first definition of `name` (a call site is skipped: a definition's ')' is followed by
    an optional semantic and then '{')."""
    for m in re.finditer(r"\b" + re.escape(name) + r"\s*\(", text):
        depth, j = 1, m.end()
        while j < len(text) and depth:
            depth += {"(": 1, ")": -1}.get(text[j], 0)
            j += 1
        k = re.match(r"\s*(:\s*\w+\s*)?\{", text[j:])
        if not k:
            continue
        start = j + k.end()
        depth, e = 1, start
        while e < len(text) and depth:
            depth += {"{": 1, "}": -1}.get(text[e], 0)
            e += 1
        return text[m.start():e]
    return None


def reaches(text, name, macro, depth=5, seen=None):
    """True when `name`'s body, or a function it calls (to `depth`), contains `macro`."""
    seen = seen if seen is not None else set()
    if name in seen or depth < 0:
        return False
    seen.add(name)
    body = func_body(text, name)
    if body is None:
        return False
    if macro in body:
        return True
    head = body.find("{")
    return any(reaches(text, c, macro, depth - 1, seen) for c in set(CALL.findall(body[head:])))


def struct_body(text, name):
    m = re.search(r"\bstruct\s+" + re.escape(name) + r"\s*\{(.*?)\}\s*;", text, re.S)
    return m.group(1) if m else None


def check_pass(path, idx, block, base_dir, shared=""):
    probs = []
    pragma = lambda k: (re.search(r"#pragma\s+" + k + r"\s+(\w+)", block) or [None, None])[1]
    if re.search(r"#pragma\s+surface\b", block):
        return probs
    vert, frag, domain = pragma("vertex"), pragma("fragment"), pragma("domain")
    if not vert or not frag:
        return probs
    text = gather(strip_comments(shared + "\n" + block), base_dir, set())
    where = f"{path} pass {idx} ({vert}/{frag})"

    # the vertex input: the entry's first parameter type
    vb = func_body(text, vert)
    if vb is None:
        probs.append(f"{where}: vertex entry {vert} not found")
    else:
        pm = re.match(r"\s*[\w<>]+\s+\w+\s*\(\s*(?:inout\s+|in\s+)?(\w+)", vb) or re.search(r"\(\s*(?:inout\s+|in\s+)?(\w+)", vb)
        tin = pm.group(1) if pm else None
        if tin and tin not in BUILTIN_INPUTS:
            sb = struct_body(text, tin)
            if sb is not None and "UNITY_VERTEX_INPUT_INSTANCE_ID" not in sb:
                probs.append(f"{where}: input struct {tin} lacks UNITY_VERTEX_INPUT_INSTANCE_ID")

    # the vertex stage proper: the domain entry when tessellated (it calls the real vertex function)
    vstage = domain or vert
    for macro in ("UNITY_SETUP_INSTANCE_ID", "UNITY_INITIALIZE_VERTEX_OUTPUT_STEREO"):
        if not reaches(text, vstage, macro) and not (domain and reaches(text, vert, macro)):
            probs.append(f"{where}: {vstage} never runs {macro}")
    if "UNITY_VERTEX_OUTPUT_STEREO" not in text and "UNITY_TRANSFER_VERTEX_OUTPUT_STEREO" not in text:
        probs.append(f"{where}: no output struct carries UNITY_VERTEX_OUTPUT_STEREO")
    # 2026-11-18: UNITY_SETUP_INSTANCE_ID in the fragment entry also sets the eye (UnityInstancing.cginc's
    # UnitySetupInstanceID: under UNITY_STEREO_INSTANCING_ENABLED, unity_StereoEyeIndex = instanceID & 1), provided the
    # vertex stage passed the instance id down (UNITY_TRANSFER_INSTANCE_ID); MicroSplat's generated passes do this.
    eye_via_instance = reaches(text, frag, "UNITY_SETUP_INSTANCE_ID") and (
        reaches(text, vstage, "UNITY_TRANSFER_INSTANCE_ID") or (domain and reaches(text, vert, "UNITY_TRANSFER_INSTANCE_ID")))
    if not reaches(text, frag, "UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX") and not eye_via_instance:
        probs.append(f"{where}: {frag} never runs UNITY_SETUP_STEREO_EYE_INDEX_POST_VERTEX")
    for m in SCREEN_SAMPLER.finditer(text):
        probs.append(f"{where}: {m.group(1)} declared as sampler2D (use UNITY_DECLARE_DEPTH_TEXTURE / UNITY_DECLARE_SCREENSPACE_TEXTURE)")
    return sorted(set(probs))


def shader_files(args):
    for a in args:
        if os.path.isfile(a):
            yield a
            continue
        for root, _, files in os.walk(a):
            for f in sorted(files):
                if f.endswith(".shader"):
                    yield os.path.join(root, f)


def main(argv):
    args = argv or [os.path.dirname(os.path.abspath(__file__))]
    probs, passes, files = [], 0, 0
    for path in shader_files(args):
        with open(path, encoding="utf-8", errors="replace") as f:
            src = f.read()
        files += 1
        shared = "\n".join(m.group(2) for m in SHARED.finditer(src))
        for i, m in enumerate(BLOCK.finditer(src)):
            passes += 1
            probs += check_pass(path, i, m.group(2), os.path.dirname(path), shared)
    for p in probs:
        print(p)
    print(f"{files} shader(s), {passes} program block(s): " + ("stereo OK" if not probs else f"{len(probs)} problem(s)"))
    return 1 if probs else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
