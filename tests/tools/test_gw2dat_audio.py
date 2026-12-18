"""Data-free regression test for gw2dat_cli's voice commands (review R46b).

Builds a synthetic .dat (no Gw2.dat needed) holding txtv voice maps, a voice bank
index (BIDX) and ABNK voice banks, then runs the real gw2dat_cli on it:

  - M7: text-voices reads a txtv through the browser's checked reader, so a declared
    row count the chunk cannot hold is refused instead of read as extra zero rows.
  - M5a: voice-export writes only a whole audio file, in the browser's words: a bare
    Ogg first page, a fmt-only WAV, a STREAMINFO-only FLAC and an MP3 cut inside its
    last frame are "unsupported"; a whole WAV is written but "export only"; a whole Ogg
    Vorbis stream the decoder refuses is written with "decode": "failed".
  - M5b: 32 bytes of repeated ASCII are "unsupported", never "likely encrypted"; long
    random bytes are "likely encrypted".
  - The bank index (BIDX) is read inside its chunk: a chunk too short for its child
    arrays is refused instead of followed to a bank.
  - R46c M5a (fallback): audio-extract writes a clip the signature scan recovers only when
    it is a whole file: an ASND or ABNK cut ten bytes short, the bare cut stream, a loose
    Ogg with a damaged bit, the bare Ogg page and the fmt-only WAV give no file.
  - R46c (low): audio-bank-census probes only codecs the player decodes; a whole WAV or
    FLAC is counted export-only, not as a decode failure, in banks and standalone ASNDs,
    and a bank the walk cannot read counts what the raw scan found against what the
    validated fallback recovers.

    python -I -B test_gw2dat_audio.py <gw2dat_cli.exe> <sandbox root>

Everything it writes goes under <sandbox root>/gw2dat_audio (in the build tree).
"""

from __future__ import annotations

import csv
import json
import hashlib
import shutil
import sqlite3
import struct
import subprocess
import sys
from pathlib import Path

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


def framed(payload: bytes) -> bytes:
    """The payload with a CRC32C after every 0xFFFC bytes, as an uncompressed entry stores it."""
    out = bytearray()
    for i in range(0, len(payload), 0xFFFC):
        block = payload[i:i + 0xFFFC]
        out += block + struct.pack("<I", crc32c(block))
    return bytes(out)


def build_dat(path: Path, rows: list[bytes | None], file_table: list[tuple[int, int]]) -> None:
    """Row r holds baseId r + 1; the None row is the file-id table, (fileId, baseId) pairs."""
    table = b"".join(struct.pack("<II", f, b) for f, b in sorted(file_table))
    header_size = 40
    blobs, entries = bytearray(), []
    for payload in rows:
        raw = table if payload is None else framed(payload)
        entries.append((header_size + len(blobs), len(raw)))
        blobs += raw
    mft_offset = header_size + len(blobs)
    mft = struct.pack("<4sQIII", b"Mft\x1a", 0, len(rows) + 1, 0, 0)
    for off, size in entries:
        mft += struct.pack("<QIHHII", off, size, 0, 0, 0, 0)
    header = struct.pack("<B3sIIIIIQII", 151, b"AN\x1a", header_size, 0, 0x10000, 0, 0, mft_offset, len(mft), 0)
    path.write_bytes(header + blobs + mft)


class Pf:
    """A one-chunk packfile with 64-bit pointers, built front to back."""

    def __init__(self, container: bytes, chunk: bytes, version: int) -> None:
        self.b = bytearray(b"PF" + struct.pack("<HHH", 5, 0, 12) + container)
        self.chunk = len(self.b)
        self.b += chunk + struct.pack("<IHHI", 0, version, 16, 0)

    def u32(self, v: int) -> None:
        self.b += struct.pack("<I", v)

    def zeros(self, n: int) -> None:
        self.b += bytes(n)

    def array_ptr(self, count: int) -> int:
        at = len(self.b)
        self.b += struct.pack("<Iq", count, 0)
        return at

    def pointer(self) -> int:
        at = len(self.b)
        self.b += struct.pack("<q", 0)
        return at

    def point(self, field: int, target: int) -> None:
        """Aim the array_ptr at `field` (its pointer half is self-relative)."""
        struct.pack_into("<q", self.b, field + 4, target - (field + 4))

    def point_ptr(self, field: int, target: int) -> None:
        struct.pack_into("<q", self.b, field, target - field)

    def place(self, field: int, data: bytes) -> None:
        self.point(field, len(self.b))
        self.b += data

    def finish(self) -> bytes:
        struct.pack_into("<I", self.b, self.chunk + 4, len(self.b) - self.chunk - 8)
        return bytes(self.b)


TXTV_ROOT = 12 + 16


def txtv(pairs: list[tuple[int, int]], declared: int | None = None) -> bytes:
    """TextPackVoices {array_ptr voices -> {u32 textId, u32 voiceId}}; `declared` overrides the count."""
    p = Pf(b"txtv", b"txtv", 0)
    arr = p.array_ptr(len(pairs))
    p.point(arr, len(p.b))
    for t, v in pairs:
        p.u32(t)
        p.u32(v)
    out = bytearray(p.finish())
    if declared is not None:
        struct.pack_into("<I", out, TXTV_ROOT, declared)
    return bytes(out)


def asnd(audio: bytes) -> bytes:
    """A PF ASND v2 (WaveformDataV2) holding `audio` as audioData."""
    p = Pf(b"ASND", b"ASND", 2)
    p.zeros(8 + 8 + 28)                     # length, offset, reservedData*, 2 reserved .. flags
    p.b += bytes([1, 0, 0, 0, 1, 0, 0, 0])  # format, reserved, numChannels, reserved
    a = p.array_ptr(len(audio))
    p.array_ptr(0)
    p.place(a, audio)
    return p.finish()


def bank(slots: list[tuple[int, bytes]]) -> bytes:
    """A V2 64-bit ABNK bank; an empty `data` is an empty slot."""
    p = Pf(b"ABNK", b"BKCK", 2)
    p.zeros(16)
    arr = p.array_ptr(len(slots))
    p.zeros(8)
    p.point(arr, len(p.b))
    fields = []
    for vid, data in slots:
        p.u32(vid)
        p.u32(0)
        p.zeros(16 + 8 + 4)
        fields.append(p.array_ptr(len(data)))
    for (vid, data), f in zip(slots, fields):
        if data:
            p.place(f, data)
        else:
            p.point(f, f)
    return p.finish()


def fileref(file_id: int) -> bytes:
    return struct.pack("<HH", 0x100 + (file_id - 1) % 0xFF00, 0x100 + (file_id - 1) // 0xFF00)


BIDX_ROOT = 12 + 16


def bank_index(banks: list[int], bidx_size: int | None = None) -> bytes:
    """ABIX / BIDX: one language whose bank list names `banks` (0 = none); `bidx_size` overrides the chunk size."""
    p = Pf(b"ABIX", b"BIDX", 0)
    langs = p.array_ptr(1)
    p.point(langs, len(p.b))
    names = p.array_ptr(len(banks))
    p.point(names, len(p.b))
    ptrs = [p.pointer() for _ in banks]
    for ptr, fid in zip(ptrs, banks):
        if fid:
            p.point_ptr(ptr, len(p.b))
            p.b += fileref(fid)
    out = bytearray(p.finish())
    if bidx_size is not None:
        struct.pack_into("<I", out, 12 + 4, bidx_size)
    return bytes(out)


def mp3(frames: int) -> bytes:
    """MPEG-1 Layer III frames, 128 kbps, 44.1 kHz, 417 bytes each."""
    return b"".join(b"\xff\xfb\x90\x00" + bytes([i + 1]) * 413 for i in range(frames))


def ogg_crc(page: bytes) -> int:
    crc = 0
    for byte in page:
        crc ^= byte << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc


def ogg_page(flags: int, seq: int, granule: int, packets: list[bytes]) -> bytes:
    head = b"OggS" + bytes([0, flags]) + struct.pack("<qIII", granule, 0x1234, seq, 0)
    page = bytearray(head + bytes([len(packets)]) + bytes(len(k) for k in packets) + b"".join(packets))
    struct.pack_into("<I", page, 22, ogg_crc(bytes(page)))
    return bytes(page)


def ogg_vorbis() -> bytes:
    """A structurally whole Ogg Vorbis stream whose setup header is filler: it validates, it does not decode."""
    ident = b"\x01vorbis" + struct.pack("<IBIiiiBB", 0, 1, 44100, 0, 0, 0, 0xB8, 1)
    comment = b"\x03vorbis" + struct.pack("<I", 4) + b"test" + struct.pack("<I", 0) + b"\x01"
    setup = b"\x05vorbis\x00BCV" + b"\x42" * 29   # one codebook's sync, then filler
    return (ogg_page(2, 0, 0, [ident]) + ogg_page(0, 1, 0, [comment, setup])
            + ogg_page(4, 2, 4096, [b"\x20" * 60, b"\x24" * 60]))


def wav(samples: int) -> bytes:
    fmt = struct.pack("<HHIIHH", 1, 1, 8000, 16000, 2, 16)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", samples) + b"\x10" * samples
    return b"RIFF" + struct.pack("<I", len(body)) + body


def flac_crc8(data: bytes) -> int:
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def flac_crc16(data: bytes) -> int:
    crc = 0
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x8005) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def flac(frames: int) -> bytes:
    """fLaC, STREAMINFO (mono 16-bit 8 kHz), a last PADDING block, then whole CONSTANT-subframe frames."""
    out = b"fLaC" + bytes([0, 0, 0, 34]) + bytes([0x10, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0x01, 0xF4, 0, 0xF0]) + bytes(20)
    out += bytes([0x81, 0, 0, 4]) + bytes(4)
    for i in range(frames):
        head = bytes([0xFF, 0xF8, 0x14, 0x08, i])
        frame = head + bytes([flac_crc8(head), 0x00]) + struct.pack(">H", 0x1234 + i)
        out += frame + struct.pack(">H", flac_crc16(frame))
    return out


def archive_revision(path: Path) -> str:
    """ArchiveIdentity::to_string() of a .dat build_dat wrote (castlemist::db::archive_identity_of)."""
    data = path.read_bytes()
    mft_offset = struct.unpack_from("<Q", data, 24)[0]
    count = struct.unpack_from("<I", data, mft_offset + 12)[0] - 1
    rows = [struct.unpack_from("<QIHHII", data, mft_offset + 24 + 24 * i) for i in range(count)]
    off, size = rows[1][0], rows[1][1]                       # row 1: the file-id table
    pairs = sorted({f: b for f, b in (struct.unpack_from("<II", data, off + 8 * k) for k in range(size // 8)) if b}.items())
    h = hashlib.sha256(b"castlemist archive revision v1\0")
    h.update(struct.pack("<Q", count))
    for o, sz, comp, _flag, _counter, crc in rows:
        h.update(struct.pack("<QIHI", o, sz, comp, crc))
    h.update(struct.pack("<Q", len(pairs)))
    for f, b in pairs:
        h.update(struct.pack("<II", f, b))
    return f"cmrev1:{count}:{len(pairs)}:{h.hexdigest()}"


def write_index(path: Path, revision: str, rows: dict[int, str]) -> None:
    """A complete index of `revision` listing baseId -> container."""
    path.unlink(missing_ok=True)
    db = sqlite3.connect(path)
    db.executescript(
        "CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT);"
        "CREATE TABLE entries (base_id INTEGER PRIMARY KEY, type TEXT, container TEXT, error TEXT, magic TEXT,"
        " size INTEGER, size_stripped INTEGER, size_final INTEGER, uncompressed_size INTEGER, comp_flag INTEGER,"
        " actually_compressed INTEGER);"
        "CREATE TABLE file_ids (file_id INTEGER, base_id INTEGER);"
        "CREATE TABLE chunks (base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER, struct_variant TEXT);")
    db.executemany("INSERT INTO meta VALUES (?, ?)", [("schema_version", "2"), ("generation_state", "complete"),
                                                      ("archive_revision", revision), ("generation_id", "census")])
    db.executemany("INSERT INTO entries VALUES (?, 'packfile', ?, '', 'PF', 0, 0, 0, 0, 0, 0)", sorted(rows.items()))
    db.commit()
    db.close()


def random_bytes(n: int, seed: int) -> bytes:
    x, out = seed, bytearray()
    while len(out) < n:
        x = (x * 6364136223846793005 + 1442695040888963407) & 0xFFFFFFFFFFFFFFFF
        out.append(x >> 56)
    out[0] = 0x8F
    return bytes(out)


# The review's fixtures (R46b M5a, M5b).
BARE_OGG_BOS = (b"OggS" + bytes([0, 2]) + bytes(20) + bytes([1, 7]) + b"\x01vorbis")                    # 35 bytes
FMT_ONLY_WAV = b"RIFF" + struct.pack("<I", 28) + b"WAVE" + b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, 8000, 16000, 2, 16)
STREAMINFO_ONLY_FLAC = b"fLaC" + bytes([0x80, 0, 0, 34]) + bytes([0x10, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0x01, 0xF4, 0, 0xF0]) + bytes(20)
ABCD = b"ABCD" * 8


def cli(exe: str, *args: str) -> dict:
    proc = subprocess.run([exe, *args], capture_output=True, text=True, timeout=60)
    try:
        return json.loads(proc.stdout.strip().splitlines()[-1])
    except (IndexError, json.JSONDecodeError):
        FAILS.append(f"{args}: no JSON (exit {proc.returncode}): {proc.stdout!r} {proc.stderr!r}")
        return {}


# fileIds of the synthetic entries.
F_TXTV_GOOD, F_TXTV_OVERSTATED = 5001, 5002
F_INDEX, F_INDEX_SHORT, F_BANK = 6001, 6002, 6100

# Loose entries for audio-extract (R46c M5a): fileId -> (bytes, what audio-extract must write: None = nothing).
def _crc_broken_ogg() -> bytes:
    o = bytearray(ogg_vorbis())
    o[-1] ^= 1
    return bytes(o)


LOOSE = {
    7001: (asnd(mp3(6)), mp3(6)),                       # whole: written
    7002: (asnd(mp3(6))[:-10], None),                   # the ASND cut ten bytes short
    7003: (bank([(3572, asnd(mp3(6)))])[:-10], None),   # the ABNK cut ten bytes short
    7004: (mp3(6)[:-10], None),                         # the bare stream, cut
    7005: (_crc_broken_ogg(), None),                    # one damaged bit
    7006: (BARE_OGG_BOS, None),                         # 35 bytes
    7007: (FMT_ONLY_WAV, None),                         # 36 bytes
}

# Voices 10..19 live in bank F_BANK (the index's bank list entry 1 = voiceId / 10).
VOICES = [
    (10, asnd(mp3(5))),                     # a whole MP3: written, playable
    (11, asnd(BARE_OGG_BOS)),               # M5a
    (12, asnd(FMT_ONLY_WAV)),               # M5a
    (13, asnd(STREAMINFO_ONLY_FLAC)),       # M5a
    (14, asnd(mp3(6)[:-10])),               # M5a: cut inside the last frame
    (15, asnd(ABCD)),                       # M5b
    (16, asnd(wav(100))),                   # a whole WAV: written, export only
    (17, asnd(random_bytes(3000, 7))),      # likely encrypted
    (18, asnd(ogg_vorbis())),               # a whole Ogg Vorbis stream that does not decode
    (19, b""),                              # empty
]


def test_text_voices(exe: str, dat: str, work: Path) -> None:
    out = work / "voices.csv"
    r = cli(exe, "text-voices", "--dat", dat, "--file-id", str(F_TXTV_GOOD), "--out", str(out))
    check(r.get("ok") is True and r.get("rows") == 2, f"text-voices good: {r}")
    if out.is_file():
        rows = list(csv.reader(out.read_text().splitlines()))
        check(rows == [["textId", "voiceId"], ["9000", "3400"], ["9001", "3401"]], f"text-voices good rows: {rows}")
    # One stored pair, a declared count of three: a956e3e wrote 100,1 then 0,0 twice.
    bad = work / "overstated.csv"
    r = cli(exe, "text-voices", "--dat", dat, "--file-id", str(F_TXTV_OVERSTATED), "--out", str(bad))
    check(r.get("ok") is False and "txtv" in str(r.get("error", "")), f"text-voices overstated count: {r}")
    check(not bad.exists(), "text-voices overstated count wrote a file")


def export(exe: str, dat: str, work: Path, voice: int, index: int = F_INDEX) -> tuple[dict, list[Path]]:
    stem = work / f"voice{voice}"
    for old in work.glob(f"voice{voice}.*"):   # from an earlier case
        old.unlink()
    r = cli(exe, "voice-export", "--dat", dat, "--voice-id", str(voice), "--index-file-id", str(index), "--out", str(stem))
    written = sorted(work.glob(f"voice{voice}.*"))
    return r, written


def test_voice_export(exe: str, dat: str, work: Path) -> None:
    # Written and playable: the bytes are exactly the slot's audioData.
    r, files = export(exe, dat, work, 10)
    f = (r.get("files") or [{}])[0]
    check(r.get("ok") is True and f.get("codec") == "MP3" and f.get("playable") is True and f.get("status") == ""
          and f.get("decode") in ("ok", "failed"), f"voice 10 (whole MP3): {r}")
    check(len(files) == 1 and files[0].read_bytes() == mp3(5), f"voice 10 wrote {files}")
    # Not whole: refused, nothing written, in the browser's words.
    for voice, why in ((11, "unsupported: "), (12, "unsupported: no WAV data chunk"), (13, "unsupported: no FLAC audio frames"),
                       (14, "unsupported: MP3 frames that stop before the end of the data"),
                       (15, "unsupported: no supported audio stream (too short to judge)")):
        r, files = export(exe, dat, work, voice)
        check(r.get("ok") is False and f"not playable: {why}" in str(r.get("error", "")), f"voice {voice}: {r}")
        check(not files, f"voice {voice} wrote {files}")
    # A whole WAV: written, but the player does not decode it.
    r, files = export(exe, dat, work, 16)
    f = (r.get("files") or [{}])[0]
    check(r.get("ok") is True and f.get("codec") == "WAV" and f.get("playable") is False and f.get("decode") == "not tried"
          and str(f.get("status", "")).startswith("export only: WAV"), f"voice 16 (whole WAV): {r}")
    check(len(files) == 1 and files[0].suffix == ".wav" and files[0].read_bytes() == wav(100), f"voice 16 wrote {files}")
    # Long random bytes: likely encrypted (a probability, said as one).
    r, files = export(exe, dat, work, 17)
    check(r.get("ok") is False and "not playable: likely encrypted" in str(r.get("error", "")), f"voice 17: {r}")
    # A whole Ogg Vorbis stream the decoder refuses: written, its own diagnostic.
    r, files = export(exe, dat, work, 18)
    f = (r.get("files") or [{}])[0]
    check(r.get("ok") is True and f.get("codec") == "Ogg Vorbis" and f.get("playable") is True and f.get("decode") == "failed",
          f"voice 18 (Ogg that does not decode): {r}")
    check(len(files) == 1 and files[0].read_bytes() == ogg_vorbis(), f"voice 18 wrote {files}")
    # The bank index's BIDX chunk cut to its root: its child arrays and the fileref lie outside it.
    r, files = export(exe, dat, work, 10, F_INDEX_SHORT)
    check(r.get("ok") is False and "BIDX" in str(r.get("error", "")), f"voice 10 through a 20-byte BIDX: {r}")
    check(not files, f"voice 10 through a 20-byte BIDX wrote {files}")


def test_audio_extract(exe: str, dat: str, work: Path) -> None:
    out = work / "loose"
    r = cli(exe, "audio-extract", "--dat", dat, "--file-ids", ",".join(str(f) for f in LOOSE), "--out-dir", str(out))
    got = {int(f.get("fileId", 0)): f for f in r.get("files", [])}
    for fid, (_, want) in LOOSE.items():
        f = got.get(fid, {})
        written = sorted(out.glob(f"{fid}.*"))
        if want is None:
            check(f.get("error") == "no decodable audio" and not written, f"audio-extract {fid}: {f} wrote {written}")
        else:
            check(len(written) == 1 and written[0].read_bytes() == want, f"audio-extract {fid}: {f} wrote {written}")


def test_census(exe: str, work: Path) -> None:
    """A bank of a whole WAV and a whole FLAC, the same two as standalone ASNDs, and a bank cut short."""
    rows: list[bytes | None] = [
        b"ATEXDXT1" + bytes(24),                                    # baseId 1
        None,                                                       # baseId 2: the file-id table
        bank([(20, asnd(wav(100))), (21, asnd(flac(2)))]),          # baseId 3
        asnd(wav(100)),                                             # baseId 4
        asnd(flac(2)),                                              # baseId 5
        bank([(30, asnd(mp3(6)))])[:-10],                           # baseId 6: the slot table does not read
        txtv([(9000, 20)]),                                         # baseId 7: the voices the census links
    ]
    dat = work / "census.dat"
    build_dat(dat, rows, [(8001, 3), (8002, 4), (8003, 5), (8004, 6), (8005, 7)])
    index = work / "census.db"
    write_index(index, archive_revision(dat), {3: "ABNK", 4: "ASND", 5: "ASND", 6: "ABNK"})
    r = cli(exe, "audio-bank-census", "--dat", str(dat), "--index", str(index), "--asnd", "1", "--decode", "1",
            "--voices-file-id", "8005")
    c, a = r.get("counts", {}), r.get("asnd", {})
    check(r.get("ok") is True and c.get("banks") == 2 and c.get("banks_struct") == 1, f"census banks: {r}")
    check(c.get("audio_export_only") == 2 and c.get("decode_not_tried_export_only") == 2 and "decode_failed" not in c,
          f"census bank export-only slots: {c}")
    check(a.get("export_only_WAV") == 1 and a.get("export_only_FLAC") == 1
          and not any(k.startswith("decode_failed") for k in a), f"census standalone export-only: {a}")
    check(c.get("banks_fallback") == 1 and c.get("fallback_raw_scan_clips", 0) >= 1 and c.get("fallback_recovered_clips") == 0,
          f"census fallback bank: {c}")


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    exe, scratch = sys.argv[1], Path(sys.argv[2]).resolve()
    root = scratch / "gw2dat_audio"
    shutil.rmtree(root, ignore_errors=True)
    root.mkdir(parents=True)
    rows: list[bytes | None] = [
        b"ATEXDXT1" + bytes(24),                    # baseId 1
        None,                                       # baseId 2: the file-id table
        txtv([(9000, 3400), (9001, 3401)]),         # baseId 3
        txtv([(100, 1)], declared=3),               # baseId 4
        bank_index([0, F_BANK]),                    # baseId 5
        bank_index([0, F_BANK], bidx_size=20),      # baseId 6
        bank(VOICES),                               # baseId 7
    ]
    table = [(F_TXTV_GOOD, 3), (F_TXTV_OVERSTATED, 4), (F_INDEX, 5), (F_INDEX_SHORT, 6), (F_BANK, 7)]
    for fid, (data, _) in LOOSE.items():            # baseIds 8..
        rows.append(data)
        table.append((fid, len(rows)))
    dat = root / "synthetic.dat"
    build_dat(dat, rows, table)
    test_text_voices(exe, str(dat), root)
    test_voice_export(exe, str(dat), root)
    test_audio_extract(exe, str(dat), root)
    test_census(exe, root)
    shutil.rmtree(root, ignore_errors=True)
    if FAILS:
        for f in FAILS:
            print("FAIL", f)
        print(f"{len(FAILS)} check(s) failed")
        return 1
    print("OK gw2dat audio")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
