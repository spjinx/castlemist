"""gw2dat_cli and the MCP servers on bad input: every refusal is one JSON object that says why.

    python -I -B bad_input.py <gw2dat_cli.exe> <repo root>
"""
import importlib.util
import json
import os
from pathlib import Path
import sqlite3
import struct
import subprocess
import sys
import tempfile
import types


def crc32c(data):
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0x82F63B78 if crc & 1 else crc >> 1
    return crc ^ 0xFFFFFFFF


def archive(path):
    """Three rows: a RIFF (fileId 7001), the file id table, and an MP3 (fileId 7003)."""
    rows = [b'RIFF' + bytes(28), None, (b'\xff\xfb\x90\x00' + bytes(413)) * 8]
    body, table = b'', b''
    for row in rows:
        raw = struct.pack('<4I', 7001, 1, 7003, 3) if row is None else row + struct.pack('<I', crc32c(row))
        table += struct.pack('<QIHHII', 40 + 24 + 24 * len(rows) + len(body), len(raw), 0, 3, 0, 0)
        body += raw
    mft = struct.pack('<4sQIII', b'Mft\x1a', 0, len(rows) + 1, 0, 0) + table
    path.write_bytes(struct.pack('<4s5IQII', b'\x97AN\x1a', 40, 0, 512, 0, 0, 40, len(mft), 0) + mft + body)


def check(exe, repo, folder):
    def run(*args):
        p = subprocess.run([exe, *map(str, args)], capture_output=True, encoding='utf-8', stdin=subprocess.DEVNULL)
        assert p.stdout.strip(), f'{args}: no output, exit {p.returncode}'
        r = json.loads(p.stdout)
        assert (p.returncode == 0) == (r.get('ok') is True), f'{args}: exit {p.returncode}, {r}'
        return r, p.stderr

    def refused(words, *args):
        r, _ = run(*args)
        assert r.get('ok') is False and words in r.get('error', ''), f'{args}: wanted "{words}", got {r}'

    # Names in other alphabets: reading, writing, and in an error.
    for name in ('é', '日本 語'):
        refused(name, 'info', '--dat', folder / f'{name}.dat')
        sub = folder / name
        sub.mkdir()
        dat = sub / f'{name}.dat'
        archive(dat)
        assert run('info', '--dat', dat)[0]['mftEntryCount'] == 3
        run('compress', '--in', dat, '--out', sub / 'packed')
        run('decompress', '--in', sub / 'packed', '--out', sub / 'back')
        assert (sub / 'back').read_bytes() == dat.read_bytes()
        run('extract', '--dat', dat, '--file-id', 7001, '--out', sub / f'{name}.riff')
        assert (sub / f'{name}.riff').stat().st_size == 32

    # Not a Gw2.dat.
    (folder / 'zero.dat').write_bytes(bytes(4096))
    refused('not a Guild Wars 2 data file', 'info', '--dat', folder / 'zero.dat')
    whole = dat.read_bytes()
    (folder / 'cut.dat').write_bytes(whole[:80])
    refused('damaged or cut short', 'info', '--dat', folder / 'cut.dat')

    # Words where a number goes.
    for bad in ('abc', '-1', '12abc', '0x1F'):
        refused(f'"{bad}" is not a whole number', 'list', '--dat', dat, '--limit', bad)
    refused('too large', 'list', '--dat', dat, '--limit', '9' * 30)
    r, _ = run('list', '--dat', dat, '--offset', 1, '--limit', 2**64 - 1)   # offset + limit used to wrap to nothing
    assert r['count'] == 2, r

    refused('"abc" is not a number', 'fx-sim', '--dat', dat, '--file-id', 7001, '--seconds', 'abc')
    for fine in ('+1', ' 1', '1 '):   # taken before, so still taken
        r, _ = run('fx-sim', '--dat', dat, '--file-id', 7001, '--seconds', fine)
        assert 'is not a number' not in r.get('error', ''), r
    refused('Failed to open file', 'npc-list', '--dat', folder / 'none.dat')   # not "pass --cmap"

    # An output that cannot be written (a folder has its name) is an error, not a success.
    (folder / 'taken').mkdir()
    refused('cannot write', 'compress', '--in', dat, '--out', folder / 'taken')
    refused('cannot find the path', 'compress', '--in', dat, '--out', folder / 'nowhere' / 'packed')
    # A file somebody else has open: it stays as it was, and nothing is left beside it.
    open_dir = folder / 'open'
    open_dir.mkdir()
    (open_dir / 'packed').write_bytes(b'old')
    with open(open_dir / 'packed', 'rb'):
        refused('open in another program', 'compress', '--in', dat, '--out', open_dir / 'packed')
    assert [p.name for p in open_dir.iterdir()] == ['packed'] and (open_dir / 'packed').read_bytes() == b'old'
    # A path past 260 letters, and a drive that is not there.
    deep = Path('\\\\?\\' + str(folder.joinpath(*['d' * 60] * 5)))
    deep.mkdir(parents=True)
    run('compress', '--in', dat, '--out', str(deep / 'packed')[4:])
    assert (deep / 'packed').is_file()
    run('audio-extract', '--dat', dat, '--file-ids', 7003, '--out-dir', str(deep / 'sounds')[4:])
    assert len(list((deep / 'sounds').iterdir())) == 1
    gone = next((f'{c}:/x' for c in 'QXYWVU' if not os.path.exists(f'{c}:/')), None)
    if gone:
        refused('drive', 'audio-extract', '--dat', dat, '--file-ids', 7003, '--out-dir', gone)
    refused('has to end in .stl', 'print-stl', '--dat', dat, '--file-id', 7003, '--out', folder / 'thing.3mf')
    # An option the command does not have.
    for args, noted in ((('--limit', 1), False), (('--limt', 1), True)):
        r, err = run('list', '--dat', dat, *args)
        assert r['ok'] and ('has no option --limt' in err) is noted, err
    out = folder / 'audio'
    r, _ = run('audio-extract', '--dat', dat, '--file-ids', 7003, '--out-dir', out)
    made = Path(r['files'][0]['path'])
    r, _ = run('audio-extract', '--dat', dat, '--file-ids', '5,7003', '--out-dir', out)   # 5 is no file: 7003 is still written
    assert r['ok'] and 'not found' in r['files'][0]['error'] and r['files'][1]['bytes'], r
    r, _ = run('audio-extract', '--dat', dat, '--file-ids', 5, '--out-dir', out)   # nothing saved
    assert r['ok'] is False and 'not found' in r['error'], r
    made.unlink()
    made.mkdir()
    r, _ = run('audio-extract', '--dat', dat, '--file-ids', 7003, '--out-dir', out)
    assert r['ok'] is False and 'cannot write' in r['files'][0].get('error', ''), r

    # The index the user named, and why it is not used.
    (folder / 'junk.db').write_bytes(b'not a database' * 100)
    for name, words in (('none.db', 'no such file'), ('junk.db', 'junk.db')):
        r, err = run('npc-list', '--dat', dat, '--index', folder / name, '--cmap', folder / 'c.bin',
                     '--npc-cache', folder / 'n.json')
        assert r['ok'] is False and words in err, f'{name}: {r} {err!r}'

    # The MCP servers (a stand-in for the SDK, which the tools do not need).
    class FastMCP:
        def __init__(self, *_a, **_k): pass
        def tool(self, *_a, **_k): return lambda f: f

    fast = types.ModuleType('mcp.server.fastmcp')
    fast.FastMCP = FastMCP
    sys.modules.update({'mcp': types.ModuleType('mcp'), 'mcp.server': types.ModuleType('mcp.server'),
                        'mcp.server.fastmcp': fast})
    os.environ['CASTLEMIST_CLI'] = exe
    sys.path.insert(0, str(repo / 'mcp' / 'gw2dat'))

    def server(name):
        spec = importlib.util.spec_from_file_location(name + '_server', repo / 'mcp' / name / 'server.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    r = server('gw2dat')._run(['info', '--dat', str(folder / '日本.dat')])
    assert '日本.dat' in r['error'], r
    db = folder / 'a#b%20c.db'
    with sqlite3.connect(db) as c:
        c.execute('CREATE TABLE t (x)')
    c.close()
    c = server('gw2index')._conn(str(db))   # '#' and '%' cut or changed the name
    assert c.execute('SELECT count(*) FROM t').fetchone()[0] == 0
    c.close()
    from strs import parse_strs
    parse_strs(b'strs' + struct.pack('<HHBB', 14, 32, 200, 0) + b'\xff' * 8)   # 200-bit symbols: no such record


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='cm_bad_input_') as root:
        check(sys.argv[1], Path(sys.argv[2]).resolve(), Path(root))
    print('OK bad input')
