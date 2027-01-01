"""No shipped Unity shader can use more textures than Unity allows (tools/unity/check_shader_textures.py).

    python -I -B test_shader_textures.py <repo root> <sandbox root>

- every shader under tools/unity stays at 64 or below;
- the counter itself, on shaders written to <sandbox root>/shader_textures: a pass at 64 passes, one more fails, a
  texture in an include and in a CGINCLUDE block counts, a commented one and one declared twice do not.
"""

from __future__ import annotations

import importlib.util
import pathlib
import subprocess
import sys

SHADER = '''Shader "T" { SubShader {
CGINCLUDE
%(shared)s
ENDCG
Pass { Tags { "LightMode" = "ForwardBase" }
CGPROGRAM
#pragma multi_compile_fwdbase
#include "own.cginc"
#include "Packages/red.sim.lightvolumes/Shaders/LightVolumes.cginc"
// sampler2D _Commented;
sampler2D _Twice; sampler2D_float _Depth;
%(own)s
ENDCG
} } }
'''


def main() -> int:
    repo, box = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]) / "shader_textures"
    script = repo / "tools" / "unity" / "check_shader_textures.py"
    spec = importlib.util.spec_from_file_location("check_shader_textures", script)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    box.mkdir(parents=True, exist_ok=True)
    (box / "own.cginc").write_text("sampler2D _Twice;\nUNITY_DECLARE_TEX2D_NOSAMPLER(_InInclude); float4 _InInclude_ST;\n"
                                   "#define NOT_A_DECLARATION(t) UNITY_DECLARE_TEX2D(t)\n", encoding="utf-8")

    def write(n: int) -> pathlib.Path:   # n more textures than the six written out: _Twice, _Depth, _InInclude, _S, _A, _B
        own = "Texture2D<float4> _A, _B;\n" + "\n".join(f"UNITY_DECLARE_TEX2D_NOSAMPLER(_T{i});" for i in range(n))
        f = box / "t.shader"
        f.write_text(SHADER % {"shared": "samplerCUBE _S;", "own": own}, encoding="utf-8")
        return f

    bad = []
    got = mod.count(str(write(4)))
    if got != [("ForwardBase", 10, 7, 4)]:
        bad.append(f"counted {got}, expected 10 own, 7 engine, 4 light volumes")
    for n, code in ((47, 0), (48, 1)):   # 6 + 47 + 7 + 4 = 64
        r = subprocess.run([sys.executable, "-I", str(script), str(write(n))], capture_output=True, text=True)
        if r.returncode != code:
            bad.append(f"{6 + n + 11} textures: exit {r.returncode}, expected {code}\n{r.stdout}{r.stderr}")
    r = subprocess.run([sys.executable, "-I", str(script)], capture_output=True, text=True)
    print(r.stdout, end="")
    if r.returncode:
        bad.append("a shipped shader is over the limit (or none was found)")
    for b in bad:
        print("FAIL", b)
    print("FAILED" if bad else "OK shader texture limit")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
