"""Exercise the shared index builder's texture tables with a tiny synthetic archive.

    python -I -B texture_index.py <gw2index.exe>

Covers: decoded, truncated, unsupported and oversized textures; the texture_tables stamp
and each row's fingerprint and texture revision; the first incremental run over an index
from before the tables (it reads only the texture entries); a second run that writes
nothing; rows of another texture revision decoded again; a stamped index that lost its
rows refused as damaged; and a patch that turns a texture into something else.
"""
from pathlib import Path
import re
import sqlite3
import struct
import subprocess
import sys
import tempfile


def crc32c(data):
    """CRC-32C (Castagnoli): gw2index checks the tail every payload carries."""
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0x82F63B78 if crc & 1 else crc >> 1
    return crc ^ 0xFFFFFFFF


def archive(path, first):
    # baseId 1: `first`; 2: the (empty) file-id table; 3: a DXT1 whose second mip is cut
    # short; 4: an unsupported format; 5: a header past the 67,108,864-pixel bound.
    entries = [first, b'', b'ATEXDXT1' + struct.pack('<HHII', 8, 8, 40, 0)
               + bytes(32) + struct.pack('<II', 16, 0),
               b'ATEP????' + struct.pack('<HH', 8, 4),
               b'ATEXDXT1' + struct.pack('<HHII', 9000, 8000, 40, 0) + bytes(16)]
    header = struct.pack('<4s5IQII', b'\x97AN\x1a', 40, 0, 512, 0, 0, 40, 24 + 24 * len(entries), 0)
    table = struct.pack('<4sQIII', b'Mft\x1a', 0, len(entries) + 1, 0, 0)
    first_payload = 40 + 24 + 24 * len(entries)
    body = b''
    for data in entries:
        raw = data + struct.pack('<I', crc32c(data)) if data else b''
        table += struct.pack('<QIHHII', first_payload + len(body), len(raw), 0, 3, 0, 0)
        body += raw
    path.write_bytes(header + table + body)


def check(exe, folder):
    dat, db = folder / 'test.dat', folder / 'index.db'

    def run(*extra):
        return subprocess.run([exe, '--dat', str(dat), '--out', str(db), '--threads', '2', *extra],
                              capture_output=True, text=True)

    def build():
        result = run()
        assert result.returncode == 0, result.stderr
        counts = [int(n) for n in re.findall(r'(\d+) (?:rows )?written', result.stderr)]
        return max(counts) if counts else 0

    first = (b'CTEXDXT1' + struct.pack('<HHII', 8, 8, 12, 1)
             + struct.pack('<I', 0x36000000) + struct.pack('<II', 16, 0) + bytes(8))
    archive(dat, first)
    build()

    def rows(sql):
        con = sqlite3.connect(db)
        try:
            return list(con.execute(sql))
        finally:
            con.close()

    def edit(sql):
        con = sqlite3.connect(db)
        try:
            con.executescript(sql)
        finally:
            con.close()

    cols = 'base_id,fourcc,format_id,width,height,mip_count,surface_bytes,complete,error'
    assert rows(f'SELECT {cols} FROM texture_metadata WHERE base_id=1') == [
        (1, 'DXT1', 22, 8, 8, 2, 40, 1, '')]
    assert rows('SELECT * FROM texture_mips WHERE base_id=1 ORDER BY level') == [
        (1, 0, 8, 8, 1, 32), (1, 1, 4, 4, 0, 8)]
    # The level that decoded is kept beside the reason the next one did not.
    assert rows('SELECT mip_count, surface_bytes, complete, error FROM texture_metadata WHERE base_id=3') == [
        (1, 32, 0, 'ATEX: bad section size')]
    assert rows('SELECT format_id, complete, error FROM texture_metadata WHERE base_id=4') == [
        (None, 0, 'ATEX: unsupported format')]
    assert rows('SELECT width, height, mip_count, complete, error FROM texture_metadata WHERE base_id=5') == [
        (9000, 8000, 0, 0, 'ATEX: exceeds indexing limit of 64 Mi pixels')]
    # Every row carries its entry's fingerprint and the texture revision; the stamp says so.
    assert rows('SELECT COUNT(*) FROM texture_metadata t JOIN entries e USING (base_id) '
                "WHERE t.fingerprint = e.fingerprint AND t.provenance = '1'") == [(4,)]
    assert rows("SELECT value FROM meta WHERE key='texture_tables'") == [('1',)]
    assert build() == 0

    # An index from before the tables: no rows and no stamp. The next run reads the
    # four texture entries again, nothing else, and stamps the tables.
    edit("DROP TABLE texture_mips; DROP TABLE texture_metadata; DELETE FROM meta WHERE key='texture_tables';")
    assert build() == 4
    assert rows('SELECT count(*) FROM texture_mips') == [(3,)]
    assert rows("SELECT value FROM meta WHERE key='texture_tables'") == [('1',)]
    assert build() == 0

    # Rows and stamp of another texture revision: decoded again.
    edit("UPDATE texture_metadata SET provenance='0'; UPDATE meta SET value='0' WHERE key='texture_tables';")
    assert build() == 4
    assert rows("SELECT DISTINCT provenance FROM texture_metadata") == [('1',)]

    # Stamped complete but missing its rows: damaged, so it is not replaced unasked.
    edit('DELETE FROM texture_mips WHERE base_id=1;')
    damaged = run()
    assert damaged.returncode != 0 and 'incomplete texture metadata' in damaged.stderr, damaged.stderr
    assert run('--replace-damaged').returncode == 0
    assert rows('SELECT count(*) FROM texture_mips WHERE base_id=1') == [(2,)]

    # A patch that makes baseId 1 something else takes its texture rows with it.
    archive(dat, b'other')
    build()
    for table in ('texture_mips', 'texture_metadata'):
        assert not rows(f'SELECT * FROM {table} WHERE base_id=1')
    assert rows("SELECT value FROM meta WHERE key='texture_tables'") == [('1',)]
    assert rows('PRAGMA integrity_check') == [('ok',)]


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        check(sys.argv[1], Path(tmp))
    print('Texture indexing tests passed')
