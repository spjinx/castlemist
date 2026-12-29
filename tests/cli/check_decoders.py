"""gw2dat_cli extract on damaged, cut-off and movie-sized entries, and check-decoders.

    python -I -B check_decoders.py <gw2dat_cli.exe>
"""
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
import tempfile

TABLE = [0] * 256
for i in range(256):
    c = i
    for _ in range(8):
        c = (c >> 1) ^ 0x82F63B78 if c & 1 else c >> 1
    TABLE[i] = c


def crc32c(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc = (crc >> 8) ^ TABLE[(crc ^ byte) & 0xFF]
    return crc ^ 0xFFFFFFFF


def framed(data):
    parts = [data[i:i + 0xFFFC] for i in range(0, len(data), 0xFFFC)] or [b'']
    return b''.join(p + struct.pack('<I', crc32c(p)) for p in parts)


def archive(path, rows):
    """rows: (stored bytes, packed). Row r is base id r + 1; row 1 is the file id table, file id = 7000 + base id."""
    rows = [(b'', 0) if r is None else r for r in rows]
    rows[1] = (b''.join(struct.pack('<II', 7000 + b, b) for b in range(1, len(rows) + 1) if b != 2), 0)
    body, table = b'', b''
    start = 40 + 24 + 24 * len(rows)
    for raw, packed in rows:
        table += struct.pack('<QIHHII', start + len(body), len(raw), 8 if packed else 0, 3, 0, 0)
        body += raw
    mft = struct.pack('<4sQIII', b'Mft\x1a', 0, len(rows) + 1, 0, 0) + table
    path.write_bytes(struct.pack('<4s5IQII', b'\x97AN\x1a', 40, 0, 512, 0, 0, 40, len(mft), 0) + mft + body)


def main(exe):
    def run(*args):
        p = subprocess.run([exe, *map(str, args)], capture_output=True, encoding='utf-8', stdin=subprocess.DEVNULL)
        r = json.loads(p.stdout)
        assert (p.returncode == 0) == (r['ok'] is True), (args, p.returncode, r)
        return r

    with tempfile.TemporaryDirectory(prefix='cm-check-decoders-') as folder:
        folder = Path(folder)
        rng = random.Random(128)
        text = b''.join(b'line %d of a text\r\n' % rng.randrange(500) for _ in range(9000))
        (folder / 'text').write_bytes(text)
        run('compress', '--in', folder / 'text', '--out', folder / 'packed')
        packed = (folder / 'packed').read_bytes()
        # A Bink 2 header (44 bytes) and enough noise to be copied in pieces.
        size = 1_300_000
        movie = struct.pack('<4s10I', b'KB2j', size - 8, 100, 5000, 100, 640, 360, 30, 1, 0, 0) + rng.randbytes(size - 44)
        stored = framed(movie)
        bad_movie = bytearray(stored)
        bad_movie[0x50000] ^= 1
        bad_packed = bytearray(packed)
        bad_packed[len(packed) // 2] ^= 1
        not_packed = framed(struct.pack('<II', 8, 100) + bytes(range(256)))   # flagged as packed, but it is not
        dat = folder / 'a.dat'
        archive(dat, [(framed(b'first file'), 0), None, (packed, 1), (stored, 0), (bytes(bad_movie), 0),
                      (bytes(bad_packed), 1), (framed(text), 0), (not_packed, 1)])
        out = folder / 'out'

        for base, want, ext in ((3, text, None), (4, movie, '.bk2'), (7, text, None)):
            r = run('extract', '--dat', dat, '--base-id', base, '--out', out)
            assert out.read_bytes() == want and r['bytesWritten'] == len(want), r
            assert ext in (None, r['extension']), r
        assert r['replaced'] is True

        # A wrong checksum: the reason, no new file, and an older file stays as it was.
        for base in (5, 6):
            r = run('extract', '--dat', dat, '--base-id', base, '--out', out)
            assert 'damaged' in r['error'] and 'checksum' in r['error'], r
            assert out.read_bytes() == text
            r = run('extract', '--dat', dat, '--base-id', base, '--out-dir', folder / 'none')
            assert not r['ok'] and not list((folder / 'none').glob('*')), r
        assert 'part 6 of 20' in run('extract', '--dat', dat, '--base-id', 5, '--out', out)['error']
        assert not list(folder.glob('*.part'))

        # check-decoders: one entry, a list, a sample.
        r = run('check-decoders', '--dat', dat, '--file-id', 7003)
        assert (r['checked'], r['packed'], r['bytes'], r['different'], r['damaged']) == (1, 1, len(text), [], []), r
        (folder / 'ids').write_text('3\n4\n\n7\n')
        r = run('check-decoders', '--dat', dat, '--base-ids', folder / 'ids', '--threads', 2)
        assert (r['checked'], r['stored'], r['bytes']) == (3, 2, 2 * len(text) + len(movie)), r
        r = run('check-decoders', '--dat', dat, '--sample', 100)
        assert r['checked'] == 6 and r['different'] == [] and [d['baseId'] for d in r['damaged']] == [5, 6], r   # not rows 1 and 2
        assert [d['baseId'] for d in r['notPacked']] == [8], r
        assert not run('check-decoders', '--dat', dat, '--base-id', 2)['ok']
        assert not run('check-decoders', '--dat', dat)['ok']
        assert not run('check-decoders', '--dat', dat, '--base-id', 3, '--sample', 2)['ok']

        # The archive ends inside its last entry.
        archive(dat, [(framed(b'first file'), 0), None, (framed(b'x'), 0), (stored, 0)])
        whole = dat.read_bytes()
        dat.write_bytes(whole[:-1000])
        r = run('extract', '--dat', dat, '--base-id', 4, '--out', out)
        assert 'cut short' in r['error'] and out.read_bytes() == text, r
        assert 'cut short' in run('check-decoders', '--dat', dat, '--base-id', 4)['damaged'][0]['error']
        assert not list(folder.glob('*.part'))
    print('OK check decoders')


main(sys.argv[1])
