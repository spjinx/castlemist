"""Data-free check that gw2index writes its index under the exact --out name, non-ASCII
characters included (T09b-F12: argv is in the ANSI code page; --out is now read from the wide
command line and handed to SQLite as UTF-8).

    python -I -B test_gw2index_path.py <gw2index.exe> <repo root> <sandbox root>

Builds the five-row synthetic .dat of test_gw2dat_ids.py under <sandbox root>/gw2index_path.
"""

from __future__ import annotations

import importlib.util
import shutil
import sqlite3
import subprocess
import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    exe, repo, sandbox = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]) / "gw2index_path"
    shutil.rmtree(sandbox, ignore_errors=True)
    sandbox.mkdir(parents=True)
    spec = importlib.util.spec_from_file_location("gw2dat_ids", repo / "tests" / "tools" / "test_gw2dat_ids.py")
    ids = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ids)
    dat = sandbox / "synth.dat"
    ids.build_dat(dat)
    out = sandbox / "índice_ü.db"   # "índice_ü.db"
    r = subprocess.run([exe, "--dat", str(dat), "--out", str(out)], capture_output=True)
    if r.returncode != 0:
        print("gw2index failed: %r" % r.stderr[-400:])
        return 1
    names = sorted(p.name for p in sandbox.iterdir())
    if names != ["synth.dat", out.name]:
        print("expected the index under its exact name, found %s" % ascii(names))
        return 1
    with sqlite3.connect(out) as db:
        n = db.execute("SELECT COUNT(*) FROM entries").fetchone()[0]
    if n != 5:
        print("expected 5 entries, found %d" % n)
        return 1
    shutil.rmtree(sandbox, ignore_errors=True)
    print("OK gw2index path")
    return 0


if __name__ == "__main__":
    sys.exit(main())
