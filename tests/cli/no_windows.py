"""gw2dat_cli and gw2index hold no windows and no renderer.

    python -I -B no_windows.py <program>...

A program built from the static layers takes in every source file it needs one function of, and
all that this file needs. One helper in the wrong file once made gw2dat_cli 18 MB larger: it held
all windows of castlemist.exe. The DLLs a program asks Windows for show this: only a window needs
the common controls, their themes, the file dialogs and the drawing of GDI.

When this fails: find the helper that gw2dat_cli calls in a window's source file, and move it to a
file of its own (src/ui/plain_text.cpp is one).
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

WINDOW_DLLS = {"comctl32.dll", "comdlg32.dll", "gdi32.dll", "uxtheme.dll"}


def imports(data: bytes) -> set[str]:
    pe = struct.unpack_from("<I", data, 60)[0]
    if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("not a Windows program")
    count, optional = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    if struct.unpack_from("<H", data, pe + 24)[0] != 0x20B:
        raise ValueError("not a 64-bit program")
    sections = [struct.unpack_from("<IIII", data, pe + 24 + optional + 40 * i + 8) for i in range(count)]

    def at(rva: int) -> int:
        for size, start, raw, where in sections:
            if start <= rva < start + max(size, raw):
                return where + rva - start
        raise ValueError("an address outside the program")

    names, spot = set(), at(struct.unpack_from("<I", data, pe + 24 + 112 + 8)[0])
    while (name := struct.unpack_from("<I", data, spot + 12)[0]) != 0:
        begin = at(name)
        names.add(data[begin:data.index(b"\0", begin)].decode("ascii").lower())
        spot += 20
    return names


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    bad = 0
    for program in map(Path, sys.argv[1:]):
        found = imports(program.read_bytes())
        if "kernel32.dll" not in found:
            print(f"{program.name}: its list of DLLs was not read right")
            bad += 1
        if windows := sorted(found & WINDOW_DLLS):
            print(f"{program.name} holds windows: it asks for {', '.join(windows)}")
            bad += 1
    if not bad:
        print("OK no windows")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
