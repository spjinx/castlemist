"""GW2 bgfx shader blob (gw2dat_cli amat --out-dir: vs_N/ps_N.bgfxsh) -> its uniform table + the raw DXBC.

Usage: python tools/shaders/bgfx2dxbc.py <blob>   prints the uniforms (byte offset = cb0[off/16]), writes <blob>.cso
Disassemble: fxc /nologo /dumpbin <blob>.cso (Windows Kits 10 x64). docs/research/gw2-shaders-dxbc.md; 2026-11-05.
"""
import struct, sys
b = open(sys.argv[1], 'rb').read()
magic = b[:3].decode('latin1'); ver = b[3]
o = 4
o += 4            # hashIn
if ver >= 6: o += 4   # hashOut
cnt = struct.unpack_from('<H', b, o)[0]; o += 2
print(magic, 'v%d' % ver, cnt, 'uniforms')
for _ in range(cnt):
    n = b[o]; o += 1
    name = b[o:o+n].decode('latin1'); o += n
    typ, num = b[o], b[o+1]; o += 2
    reg, rc = struct.unpack_from('<HH', b, o); o += 4
    if ver >= 8: o += 2
    if ver >= 10: o += 2
    kind = 'sampler' if typ & 0x10 and (typ & 0xF) == 0 or typ & 0x20 else ['Sampler','?','Vec4','Mat3','Mat4'][typ & 0xF] if (typ & 0xF) < 5 else hex(typ)
    print('  %-14s type=0x%02x num=%d byteoff=%d (cb0[%d]) regs=%d' % (name, typ, num, reg, reg // 16, rc))
size = struct.unpack_from('<I', b, o)[0]; o += 4
open(sys.argv[1] + '.cso', 'wb').write(b[o:o+size])
print('dxbc', size, 'bytes')
