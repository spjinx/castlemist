"""Data-free regression test for gw2dat_cli's id resolution and the gw2dat MCP
passthrough (T02-F02, T07-F10, T08-F10; contract K2 step 1).

Builds a five-row synthetic .dat (no Gw2.dat needed) whose neighbouring rows
hold different types, then checks that `resolve`, `lookup`, `sniff` and the
MCP tools agree on one rule: baseId is 1-based, its entry is MFT row
baseId - 1, a fileId reaches its row through its baseId, and 0 is never an id.

    python -I -B test_gw2dat_ids.py <gw2dat_cli.exe> <repo root> <sandbox root> [<world_measure_terrain.exe>]

(-B: the MCP servers are imported from the source tree, and no __pycache__
may be written beside them.) It also checks that the other 32-bit id flags
(NPC, voice, content, palette, prop, skill seed, --extra-asset, API map,
audio settings) and, when its path is given, world_measure_terrain refuse
an overflowing or malformed id by name (R8-6).

Everything it writes goes under <sandbox root>/gw2dat_ids (in the build tree),
with a sentinel file at every level and in the working directory it moves to;
the test fails unless they all survive.
"""

from __future__ import annotations

import json
import os
import struct
import subprocess
import sys
import shutil
import types
from pathlib import Path

# Rows, as (payload, kind). Row r holds baseId r + 1. Neighbours differ in type,
# so reading the wrong row shows up as the wrong type.
ROW_PAYLOADS = [
    # row 0 / baseId 1: an 8x8 DXT1 texture with a truncated second mip
    b"ATEXDXT1" + struct.pack("<HHII", 8, 8, 40, 0) + bytes(32) + struct.pack("<I", 16),
    None,                                       # row 1 / baseId 2: the file-id table
    b"PF\x01\x00\x00\x00\x00\x00MODL" + bytes(20),  # row 2 / baseId 3: packfile MODL
    b"RIFF" + bytes(28),                        # row 3 / baseId 4: riff
    b"strs" + bytes(28),                        # row 4 / baseId 5: strs (last row)
]
EXPECT_TYPE = {1: "texture", 3: "packfile", 4: "riff", 5: "strs"}

# fileId -> baseId. fileId 0 is a slot that must never resolve; 9009 points
# past the last row.
FILE_TABLE = [(0, 3), (7001, 4), (7002, 1), (7003, 5), (7004, 3), (9009, 9)]

FAILS: list[str] = []


def check(cond: bool, what: str) -> None:
    if not cond:
        FAILS.append(what)


def crc32c(data: bytes) -> int:
    """CRC-32C (Castagnoli), the framing GW2 puts after every payload block."""
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0x82F63B78 if crc & 1 else crc >> 1
    return crc ^ 0xFFFFFFFF


def build_dat(path: Path) -> None:
    table = b"".join(struct.pack("<II", f, b) for f, b in sorted(FILE_TABLE))
    header_size = 40
    blobs, entries = bytearray(), []
    for payload in ROW_PAYLOADS:
        # Ordinary entries carry a CRC32C tail, as in a real Gw2.dat (strip_crc32 drops
        # it; gw2index checks it -- review R20 #1). The file-id table is read raw,
        # size = 8 * pairs.
        raw = table if payload is None else payload + struct.pack("<I", crc32c(payload))
        entries.append((header_size + len(blobs), len(raw)))
        blobs += raw
    mft_offset = header_size + len(blobs)
    mft = struct.pack("<4sQIII", b"Mft\x1a", 0, len(ROW_PAYLOADS) + 1, 0, 0)
    for off, size in entries:
        mft += struct.pack("<QIHHII", off, size, 0, 0, 0, 0)
    header = struct.pack("<B3sIIIIIQII", 151, b"AN\x1a", header_size, 0, 0x10000, 0, 0, mft_offset, len(mft), 0)
    assert len(header) == header_size
    path.write_bytes(header + blobs + mft)


def cli(exe: str, *args: str) -> dict:
    proc = subprocess.run([exe, *args], capture_output=True, text=True, timeout=60)
    try:
        return json.loads(proc.stdout.strip().splitlines()[-1])
    except (IndexError, json.JSONDecodeError):
        FAILS.append(f"{args}: no JSON (exit {proc.returncode}): {proc.stdout!r} {proc.stderr!r}")
        return {}


def test_cli(exe: str, dat: str) -> None:
    # resolve as a baseId: the entry read is row baseId - 1, for every baseId,
    # including the first and the last (which used to read as out of range).
    for base, kind in EXPECT_TYPE.items():
        r = cli(exe, "resolve", "--dat", dat, "--id", str(base))["asBaseId"]
        check(r.get("valid") is True, f"resolve {base}: asBaseId not valid: {r}")
        check(r.get("type") == kind, f"resolve {base}: asBaseId type {r.get('type')} != {kind}")
        check(r.get("mftIndex") == base - 1, f"resolve {base}: mftIndex {r.get('mftIndex')} != {base - 1}")
        s = cli(exe, "sniff", "--dat", dat, "--base-id", str(base))
        check(s.get("type") == r.get("type") and s.get("index") == r.get("mftIndex"),
              f"resolve {base} disagrees with sniff --base-id: {r} vs {s}")
        i = cli(exe, "sniff", "--dat", dat, "--index", str(base - 1))
        check(i.get("type") == kind, f"sniff --index {base - 1}: {i}")

    r = cli(exe, "resolve", "--dat", dat, "--id", "6")["asBaseId"]
    check(r.get("valid") is False, f"resolve 6 (past the last baseId) should be invalid: {r}")

    # id 0: never a baseId, never a fileId (even with a 0 slot in the table).
    z = cli(exe, "resolve", "--dat", dat, "--id", "0")
    check(z.get("asBaseId", {}).get("valid") is False, f"resolve 0: asBaseId should be invalid: {z}")
    check("0" in str(z.get("asBaseId", {}).get("error", "")), f"resolve 0: error should name 0: {z}")
    check(z.get("asFileId", {}).get("found") is False, f"resolve 0: asFileId should not be found: {z}")
    check(cli(exe, "sniff", "--dat", dat, "--base-id", "0").get("ok") is False, "sniff --base-id 0 should fail")
    check(cli(exe, "sniff", "--dat", dat, "--file-id", "0").get("ok") is False, "sniff --file-id 0 should fail")
    lz = cli(exe, "lookup", "--dat", dat, "--file-id", "0")
    check(lz.get("found") is False and lz.get("mftIndex") is None, f"lookup --file-id 0: {lz}")
    check(cli(exe, "lookup", "--dat", dat, "--base-id", "0").get("ok") is False, "lookup --base-id 0 should fail")
    lb = cli(exe, "lookup", "--dat", dat, "--base-id", "4")
    check(lb.get("fileIds") == [7001] and lb.get("mftIndex") == 3, f"lookup --base-id 4: {lb}")

    # resolve as a fileId agrees with sniff --file-id, and lookup's mftIndex is
    # the row extract --index takes.
    for fid, base in FILE_TABLE:
        if fid == 0 or base > len(ROW_PAYLOADS) or base == 2:
            continue
        a = cli(exe, "resolve", "--dat", dat, "--id", str(fid))["asFileId"]
        s = cli(exe, "sniff", "--dat", dat, "--file-id", str(fid))
        check(a.get("found") is True and a.get("baseId") == base, f"resolve {fid}: asFileId {a}")
        check(a.get("type") == s.get("type") == EXPECT_TYPE[base],
              f"resolve {fid}: asFileId type {a.get('type')} vs sniff {s.get('type')} vs {EXPECT_TYPE[base]}")
        check(a.get("mftIndex") == s.get("index") == base - 1, f"resolve {fid}: mftIndex {a} vs sniff {s}")
        lk = cli(exe, "lookup", "--dat", dat, "--file-id", str(fid))
        check(lk.get("baseId") == base and lk.get("mftIndex") == base - 1, f"lookup --file-id {fid}: {lk}")
        ix = cli(exe, "sniff", "--dat", dat, "--index", str(lk.get("mftIndex")))
        check(ix.get("type") == s.get("type"), f"lookup {fid} -> sniff --index picks another entry: {ix} vs {s}")

    far = cli(exe, "resolve", "--dat", dat, "--id", "9009")["asFileId"]
    check(far.get("found") is True and far.get("valid") is False, f"resolve 9009 (baseId past the end): {far}")
    lf = cli(exe, "lookup", "--dat", dat, "--file-id", "9009")
    check(lf.get("baseId") == 9 and lf.get("mftIndex") is None, f"lookup --file-id 9009: {lf}")
    miss = cli(exe, "lookup", "--dat", dat, "--file-id", "5555")
    check(miss.get("found") is False and miss.get("mftIndex") is None, f"lookup --file-id 5555: {miss}")
    test_cli_id_parser(exe, dat)


# Past 32 bits, these used to be truncated onto a real id: 4294974297 is
# 2**32 + 7001 and 4294967300 is 2**32 + 4 (review R4 I1).
WRAP_FILE = (1 << 32) + 7001
WRAP_BASE = (1 << 32) + 4


def out_of_range(r: dict, flag: str) -> bool:
    return r.get("ok") is False and f"{flag} out of range" in str(r.get("error", ""))


def test_cli_id_parser(exe: str, dat: str) -> None:
    """One checked id parser on every entry point that takes a file or base id."""
    # Controls: the unwrapped ids answer, so a refusal below is the parser's.
    check(cli(exe, "lookup", "--dat", dat, "--search-file-id", "7001").get("fileIds") == [7001],
          "lookup --search-file-id 7001 control")
    check(cli(exe, "lookup", "--dat", dat, "--search-base-id", "4").get("baseIds") == [4],
          "lookup --search-base-id 4 control")
    cases = [
        (("lookup", "--search-file-id", str(WRAP_FILE)), "--search-file-id"),
        (("lookup", "--search-base-id", str(WRAP_BASE)), "--search-base-id"),
        (("lookup", "--file-id", str(WRAP_FILE)), "--file-id"),
        (("lookup", "--base-id", str(WRAP_BASE)), "--base-id"),
        (("resolve", "--id", str(WRAP_FILE)), "--id"),
        (("sniff", "--file-id", str(WRAP_FILE)), "--file-id"),
        (("sniff", "--base-id", str(WRAP_BASE)), "--base-id"),
        (("sniff", "--index", str((1 << 32) + 3)), "--index"),
        (("extract", "--file-id", str(WRAP_FILE), "--out", str(Path(dat).parent / UNUSED_OUT[0])), "--file-id"),
        (("texture", "--full", "--file-id", str(WRAP_FILE), "--out", str(Path(dat).parent / UNUSED_OUT[1])), "--file-id"),
        (("lookup", "--search-file-id", "99999999999999999999999"), "--search-file-id"),   # past 64 bits too
    ]
    for (cmd, *rest), flag in cases:
        r = cli(exe, cmd, "--dat", dat, *rest)
        check(out_of_range(r, flag), f"{cmd} {' '.join(rest)}: expected '{flag} out of range', got {r}")
    for bad in ("-1", "+7001", " 7001", "7001abc", "0x1b59", ""):
        r = cli(exe, "lookup", "--dat", dat, "--search-file-id", bad)
        check(r.get("ok") is False and "is not an id" in str(r.get("error", "")),
              f"lookup --search-file-id {bad!r}: expected 'is not an id', got {r}")
    # The largest 32-bit id is an id: parsed, simply not in the table.
    top = cli(exe, "lookup", "--dat", dat, "--file-id", "4294967295")
    check(top.get("ok") is True and top.get("found") is False, f"lookup --file-id 4294967295: {top}")
    h = cli(exe, "--help")
    check(h.get("ok") is True and any("mftIndex" in n and "baseId - 1" in n for n in h.get("notes", [])),
          f"--help should carry the lookup migration note: {h}")
    # The command-line reference (castlemist/core/cli_reference.h): --help lists every command
    # with its flags, <command> --help that command alone, and a command it lacks is refused.
    names = {c.get("command") for c in h.get("commands", []) if c.get("program") == "gw2dat_cli"}
    check({"info", "lookup", "world-export", "history record"} <= names, f"--help commands: {sorted(names)[:8]}...")
    check(any(e.get("name") == "GW2_MAPWIN" for e in h.get("environment", [])), "--help should list the environment hooks")
    one = cli(exe, "lookup", "--help")
    flags = [f.get("name") for c in one.get("commands", []) for f in c.get("flags", [])]
    check(len(one.get("commands", [])) == 1 and "--search-file-id" in flags and one.get("usage", "").startswith("gw2dat_cli lookup --dat"),
          f"lookup --help: {one.get('usage')} {flags}")
    bad = cli(exe, "no-such-command", "--dat", dat)
    check(bad.get("ok") is False and "unknown command: no-such-command" in str(bad.get("error", "")), f"unknown command: {bad}")


def is_junk(r: dict, flag: str) -> bool:
    return r.get("ok") is False and f"{flag} is not an id" in str(r.get("error", ""))


def test_cli_other_ids(exe: str, dat: str, unused: Path) -> None:
    """R8-6: the other 32-bit id flags take the same parser, with their own
    names in the message, and fail before any catalogue, content map, index,
    template or dat is read -- so a refusal here is the parser's, not a
    missing input's (none of those inputs is given)."""
    big, junk = str((1 << 32) + 1), "12junk"
    out = str(unused / "unused_out")
    cases = [
        (("npc-show", "--id", big), "--id", out_of_range),
        (("npc-show", "--id", junk), "--id", is_junk),
        (("npc-folder", "--id", big, "--out-dir", out), "--id", out_of_range),
        (("npc-export", "--id", junk, "--out-dir", out), "--id", is_junk),
        (("npc-model", "--id", big), "--id", out_of_range),
        (("voice-export", "--dat", dat, "--voice-id", big), "--voice-id", out_of_range),
        (("palette", "--id", str(1 << 32)), "--id", out_of_range),
        (("palette", "--id", "7x"), "--id", is_junk),
        (("users", "--content-type", "1", "--content-id", big), "--content-id", out_of_range),
        (("users", "--sample-type", "64junk"), "--sample-type", is_junk),
        (("cgraph", "--content-type", str((1 << 32) + 64), "--content-id", "1"), "--content-type", out_of_range),
        (("cgraph", "--files", "7001,7002x"), "--files", is_junk),
        (("skillfx-export", "--seed", "12440," + big, "--out", out), "--seed", out_of_range),
        (("skillfx-export", "--seed", "12440", "--elite", "62x", "--out", out), "--elite", is_junk),
        (("skillfx-export", "--seed", "12440", "--extra-asset", "12440junk:59984", "--out", out),
         "--extra-asset skill", is_junk),
        (("skillfx-export", "--seed", "12440", "--extra-asset", str((1 << 32) + 12440) + ":59984", "--out", out),
         "--extra-asset skill", out_of_range),
        (("world", "--props", "5," + big), "--props", out_of_range),
        (("world-export", "--out-dir", out, "--api-map-id", "15,99999999999"), "--api-map-id", out_of_range),
        (("world-export", "--out-dir", out, "--audio-settings", "184774x"), "--audio-settings", is_junk),
    ]
    for args, flag, want in cases:
        r = cli(exe, *args)
        check(want(r, flag), f"{' '.join(args)}: expected '{flag}' {want.__name__}, got {r}")
    check(not Path(out).exists(), f"a refused call created {out}")


def test_measure_terrain(exe: str, dat: str) -> None:
    """R8-6: world_measure_terrain parses every map id before reading anything."""
    for arg, words in (("123junk", "map fileId is not an id"), (str((1 << 32) + 123), "map fileId out of range")):
        proc = subprocess.run([exe, dat, "no-such-template.json", arg], capture_output=True, text=True, timeout=60)
        check(proc.returncode == 2 and words in proc.stderr,
              f"world_measure_terrain {arg}: expected exit 2 and '{words}', got {proc.returncode} {proc.stderr!r}")


def test_mcp(exe: str, dat: str, repo: Path) -> None:
    """The MCP tools pass the CLI's answer through unchanged (no id arithmetic)."""
    os.environ["CASTLEMIST_CLI"] = exe

    class FastMCP:  # stand-in: the real SDK is not needed to call the tools
        def __init__(self, *_a, **_k): pass
        def tool(self, *_a, **_k): return lambda f: f
        def run(self): pass

    pkg = types.ModuleType("mcp")
    server_pkg = types.ModuleType("mcp.server")
    fast = types.ModuleType("mcp.server.fastmcp")
    fast.FastMCP = FastMCP
    sys.modules.update({"mcp": pkg, "mcp.server": server_pkg, "mcp.server.fastmcp": fast})
    sys.path.insert(0, str(repo / "mcp" / "gw2dat"))
    import server  # noqa: E402  (mcp/gw2dat/server.py)

    r = server.gw2_resolve(7001, dat_path=dat)
    check(r.get("asFileId", {}).get("type") == "riff" and r.get("asFileId", {}).get("mftIndex") == 3,
          f"gw2_resolve(7001): {r}")
    check(r.get("asBaseId", {}).get("valid") is False, f"gw2_resolve(7001) asBaseId: {r}")
    r = server.gw2_resolve(5, dat_path=dat)
    check(r.get("asBaseId", {}).get("type") == "strs", f"gw2_resolve(5) (last baseId): {r}")
    lk = server.gw2_lookup(file_id=7001, dat_path=dat)
    check(lk.get("baseId") == 4 and lk.get("mftIndex") == 3, f"gw2_lookup(7001): {lk}")
    a = server.gw2_sniff(index=lk.get("mftIndex"), dat_path=dat)
    b = server.gw2_sniff(base_id=4, dat_path=dat)
    c = server.gw2_sniff(file_id=7001, dat_path=dat)
    check(a.get("type") == b.get("type") == c.get("type") == "riff", f"gw2_sniff index/base_id/file_id: {a} {b} {c}")

    out = str(Path(dat).parent / "unused.png")
    r = server.gw2_decode_texture(out, file_id=7002, mip=1, dat_path=dat)
    check(r == {"ok": False, "error": "texture decode failed: ATEX: no mip level 1 "
                                    "(truncated or corrupt mip data, 1 available)"},
          f"gw2_decode_texture(mip=1) should report the damaged mip: {r}")
    r = server.gw2_decode_texture(out, file_id=7002, mip=(1 << 32), dat_path=dat)
    check(out_of_range(r, "--mip"), f"gw2_decode_texture should reject an overflowing mip level: {r}")

    # Overflow is refused by the wrapper (same wording as the CLI's parse_id),
    # and, with the wrapper's check bypassed, by the CLI itself.
    mcp_cases = [
        (lambda: server.gw2_lookup(search_file_id=WRAP_FILE, dat_path=dat), "--search-file-id"),
        (lambda: server.gw2_lookup(search_base_id=WRAP_BASE, dat_path=dat), "--search-base-id"),
        (lambda: server.gw2_lookup(file_id=WRAP_FILE, dat_path=dat), "--file-id"),
        (lambda: server.gw2_lookup(base_id=WRAP_BASE, dat_path=dat), "--base-id"),
        (lambda: server.gw2_resolve(WRAP_FILE, dat_path=dat), "--id"),
        (lambda: server.gw2_sniff(file_id=WRAP_FILE, dat_path=dat), "--file-id"),
        (lambda: server.gw2_sniff(base_id=WRAP_BASE, dat_path=dat), "--base-id"),
        (lambda: server.gw2_sniff(index=(1 << 32) + 3, dat_path=dat), "--index"),
    ]
    for call, flag in mcp_cases:
        r = call()
        check(out_of_range(r, flag), f"MCP {flag}: expected '{flag} out of range', got {r}")
    neg = server.gw2_lookup(file_id=-1, dat_path=dat)
    check(neg.get("ok") is False and "is not an id" in str(neg.get("error", "")), f"MCP file_id=-1: {neg}")
    ok = server.gw2_lookup(search_file_id=7001, dat_path=dat)
    check(ok.get("fileIds") == [7001], f"MCP search_file_id=7001 control: {ok}")
    # mcp/gw2index idx_lookup applies the same rule before touching its database.
    import importlib.util
    spec = importlib.util.spec_from_file_location("gw2index_server", repo / "mcp" / "gw2index" / "server.py")
    idx = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(idx)
    for kw, flag in (({"file_id": WRAP_FILE}, "file_id"), ({"base_id": WRAP_BASE}, "base_id")):
        r = idx.idx_lookup(db=str(Path(dat).parent / "no-such.db"), **kw)
        check(out_of_range(r, flag), f"gw2index idx_lookup {kw}: expected '{flag} out of range', got {r}")

    real_check = server._id_arg
    try:
        server._id_arg = lambda flag, value: str(value)   # the old passthrough: the CLI must refuse
        r = server.gw2_lookup(search_file_id=WRAP_FILE, dat_path=dat)
        check(out_of_range(r, "--search-file-id"), f"MCP passthrough, CLI check: {r}")
        r = server.gw2_resolve(WRAP_FILE, dat_path=dat)
        check(out_of_range(r, "--id"), f"MCP passthrough resolve, CLI check: {r}")
    finally:
        server._id_arg = real_check


# Outputs the refused extract/texture calls are given; neither may appear.
UNUSED_OUT = ("unused.bin", "unused.png")


def plant(dirs: list[Path]) -> None:
    for d in dirs:
        d.mkdir(parents=True, exist_ok=True)
        (d / "sentinel.txt").write_bytes(b"keep")


def main() -> int:
    if len(sys.argv) not in (4, 5):
        print(__doc__)
        return 2
    exe, repo, scratch = sys.argv[1], Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve()
    measure = sys.argv[4] if len(sys.argv) == 5 else None
    root = scratch / "gw2dat_ids"
    shutil.rmtree(root, ignore_errors=True)
    work, cwd = root / "dir", root / "cwd"
    levels = [scratch, root, work, cwd, cwd / "cwd_child"]
    plant(levels)
    was = os.getcwd()
    os.chdir(cwd)
    try:
        dat = str(work / "synthetic.dat")
        build_dat(Path(dat))
        test_cli(exe, dat)
        test_cli_other_ids(exe, dat, work)
        if measure:
            test_measure_terrain(measure, dat)
        else:
            print("note: world_measure_terrain not built (CASTLEMIST_WORLD_MEASURE=OFF); its id check is skipped")
        test_mcp(exe, dat, repo)
    finally:
        os.chdir(was)
    for d in levels:
        s = d / "sentinel.txt"
        check(s.is_file() and s.read_bytes() == b"keep", f"sentinel gone or changed: {s}")
    check(sorted(p.name for p in work.iterdir()) == ["sentinel.txt", "synthetic.dat"],
          f"unexpected files in {work}: {sorted(p.name for p in work.iterdir())}")
    check(sorted(p.name for p in cwd.iterdir()) == ["cwd_child", "sentinel.txt"],
          f"unexpected files in the working directory: {sorted(p.name for p in cwd.iterdir())}")
    if FAILS:
        for f in FAILS:
            print("FAIL", f)
        print(f"{len(FAILS)} check(s) failed")
        return 1
    print("OK gw2dat ids")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
