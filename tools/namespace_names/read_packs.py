"""Read the content packs that `gw2dat_cli cntc-dump` wrote and list what the name search needs.

Usage: python -I tools/namespace_names/read_packs.py <packs-dir> <out-dir>

Writes into <out-dir> (keep it outside the repository: it is game data):
  namespaces.tsv  row, code, parent row (-1 for a root)            from the root pack
  objects.tsv     namespace row, object code, content type          one line per distinct object code
  strings.txt     every readable pack string that is not a code name, one per line

An object's code name is "<namespace code>.<object code>". pack_objects() below is the one
reader of it for the Python tools; it follows the same rule as the program's
(src/format/content_objects.cpp). Only code names in the object's own namespace are kept.
"""
import json
import os
import re
import struct
import sys

SLUG = re.compile(r"^[A-Za-z0-9+/_-]{3,8}\.[A-Za-z0-9+/_-]{3,8}$")


class Pack:
    def __init__(self, data):
        self.d = data
        if data[:2] != b"PF" or data[8:12] != b"cntc":
            raise ValueError("not a cntc pack")
        pos = struct.unpack_from("<H", data, 6)[0]
        while data[pos:pos + 4] != b"Main":
            size = struct.unpack_from("<I", data, pos + 4)[0]
            pos += 8 + size
            if pos + 16 > len(data):
                raise ValueError("no Main chunk")
        self.base = pos + 16

    def array(self, i):
        p = self.base + 4 + i * 12
        count = struct.unpack_from("<I", self.d, p)[0]
        rel = struct.unpack_from("<q", self.d, p + 4)[0]
        return count, p + 4 + rel

    def text(self, pointer_at):
        rel = struct.unpack_from("<q", self.d, pointer_at)[0]
        if rel == 0:
            return ""
        start = pointer_at + rel
        end = start
        while end + 2 <= len(self.d) and self.d[end:end + 2] != b"\0\0" and end - start < 600:
            end += 2
        return self.d[start:end].decode("utf-16-le", "replace")


ABSENT = 0xFFFFFFFF


def read_types(root):
    """The type table (array 0 of the root pack): (guid, uid, data id, name offset, flag) rows."""
    count, at = root.array(0)
    return [struct.unpack_from("<4IB", root.d, at + 17 * i) for i in range(count)]


def pack_objects(pack, types):
    """Every object of a pack, in index order: (type, folder row, root row, uid, data id, name).

    The type's name field (type table, nameOffset) holds a pointer to a slot that the pack's
    string fixups (array 7) mark; that slot's string is the name. The slot can lie after
    another object, so the object's own byte range must not be searched for it. The name is
    "" when the type has no name field, the name is null, or the string is not a code name.
    root row is None for a top object, else the index row of the object this one is part of.
    """
    n_strings, s_at = pack.array(9)
    n_index, i_at = pack.array(3)
    n_fix, f_at = pack.array(7)
    size, c_at = pack.array(10)
    fixups = set(struct.unpack_from(f"<{n_fix}I", pack.d, f_at))
    for i in range(n_index):
        kind, offset, space, root = struct.unpack_from("<4I", pack.d, i_at + 16 * i)
        info = types[kind] if kind < len(types) else (ABSENT,) * 4

        def field(at, width, fmt):
            if at == ABSENT or offset + at + width > size:
                return None
            return struct.unpack_from(fmt, pack.d, c_at + offset + at)[0]

        name = ""
        slot_at = field(info[3], 8, "<Q")
        if slot_at is not None and slot_at in fixups and slot_at + 4 <= size:
            slot = struct.unpack_from("<I", pack.d, c_at + slot_at)[0]
            text = pack.text(s_at + 8 * slot) if slot < n_strings else ""
            if SLUG.match(text):
                name = text
        yield kind, space, (None if root == ABSENT else root), field(info[1], 4, "<I"), field(info[2], 4, "<I"), name


def main(argv):
    packs_dir, out_dir = argv
    os.makedirs(out_dir, exist_ok=True)
    manifest = json.load(open(os.path.join(packs_dir, "cntc_manifest.json"), encoding="utf-8"))
    entries = sorted(manifest["packs"], key=lambda p: p["fileId"])
    packs = []
    for e in entries:
        with open(os.path.join(packs_dir, f"cntc_{e['baseId']}.bin"), "rb") as fh:
            data = fh.read()
        packs.append(Pack(data) if data else None)

    root = next(p for p in packs if p and p.array(1)[0] > 0)
    count, at = root.array(1)
    codes = []
    with open(os.path.join(out_dir, "namespaces.tsv"), "w", encoding="utf-8", newline="\n") as fh:
        for i in range(count):
            code = root.text(at + 16 * i)
            parent = struct.unpack_from("<I", root.d, at + 16 * i + 12)[0]
            codes.append(code)
            fh.write(f"{i}\t{code}\t{-1 if parent == 0xFFFFFFFF else parent}\n")

    types = read_types(root)
    objects = {}
    strings = set()
    stats = {"objects": 0, "code_names": 0, "in_own_namespace": 0}
    for p in packs:
        if not p:
            continue
        n_strings, s_at = p.array(9)
        table = [p.text(s_at + 8 * i) for i in range(n_strings)]
        strings.update(s for s in table if s and not SLUG.match(s))
        for kind, space, _, _, _, name in pack_objects(p, types):
            stats["objects"] += 1
            if not name:
                continue
            stats["code_names"] += 1
            prefix, code = name.split(".")
            if space < len(codes) and codes[space] == prefix:
                stats["in_own_namespace"] += 1
                objects.setdefault((space, code), kind)
    with open(os.path.join(out_dir, "objects.tsv"), "w", encoding="utf-8", newline="\n") as fh:
        for (space, code), kind in sorted(objects.items()):
            fh.write(f"{space}\t{code}\t{kind}\n")
    with open(os.path.join(out_dir, "strings.txt"), "w", encoding="utf-8", newline="\n") as fh:
        fh.writelines(s.replace("\n", " ") + "\n" for s in sorted(strings))
    stats["distinct_objects"] = len(objects)
    stats["strings"] = len(strings)
    print(json.dumps(stats))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
