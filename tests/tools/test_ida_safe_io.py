"""Data-free tests for the IDA scripts' file safety (C2 item 3: T02-F05, T02-F11).

    python -I -B test_ida_safe_io.py <repo root> <sandbox root>

- tools/ida_safe_io.py: write_json_atomic replaces a file all at once (a failed dump leaves the old
  file and no temporary file; an unrelated "<name>.tmp" is never touched), and load_checkpoint
  resumes only a checkpoint written for the same identity, with the expected shape.
- tools/ida_restore_symbols.py, imported under stub IDA modules: a record with labels and no "lvars"
  map restores without an error, and an export whose decompilation fails keeps the lvars and labels
  already backed up (a successful one still reflects removals).

Everything it writes goes under <sandbox root>/ida_safe_io.
"""

from __future__ import annotations

import importlib.util
import json
import os
import shutil
import sys
import types
from pathlib import Path
from unittest import mock


def check(cond: bool, what: str) -> None:
    if not cond:
        raise AssertionError(what)


def load(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def test_write_json_atomic(io, d: Path) -> None:
    f = d / "gw2_annotations.json"
    io.write_json_atomic(str(f), {"v": 1}, indent=1)
    io.write_json_atomic(str(f), {"v": 2, "more": [1, 2, 3]}, indent=1, ensure_ascii=False)
    check(json.loads(f.read_text(encoding="utf-8")) == {"v": 2, "more": [1, 2, 3]}, "replaced")
    (d / "gw2_annotations.json.tmp").write_text("not ours", encoding="utf-8")
    try:
        io.write_json_atomic(str(f), {"bad": object()})   # fails part way through the dump
        check(False, "a dump that fails must raise")
    except TypeError:
        pass
    check(json.loads(f.read_text(encoding="utf-8")) == {"v": 2, "more": [1, 2, 3]}, "old file kept after a failure")
    check((d / "gw2_annotations.json.tmp").read_text(encoding="utf-8") == "not ours", "foreign .tmp untouched")
    check(sorted(p.name for p in d.iterdir()) == ["gw2_annotations.json", "gw2_annotations.json.tmp"],
          "no temporary file left: %s" % sorted(p.name for p in d.iterdir()))


def test_checkpoint(io, d: Path) -> None:
    part = str(d / "gw2_annotations.json.part")
    ident = {"module": "Gw2-64.exe", "input_md5": "ab" * 16, "idb": "C:/x/gw2.i64", "imagebase": 0x140000000,
             "scope": None, "comments_all": False, "auto_cmt_threshold": 20}
    check(io.load_checkpoint(part, ident) == (None, None), "no checkpoint")
    body = {"functions": [], "data": [], "labels": [], "comments": [{"rva": 16}], "resume": 4096}
    io.write_json_atomic(part, dict(body, identity=ident))
    state, why = io.load_checkpoint(part, ident)
    check(why is None and state["resume"] == 4096, "same identity resumes: %r" % why)
    other = dict(ident, scope=[0x140f95000, 0x140fd3000])
    state, why = io.load_checkpoint(part, other)
    check(state is None and "scope" in why, "another scope refused: %r" % why)
    state, why = io.load_checkpoint(part, dict(ident, input_md5="cd" * 16, idb="C:/y/other.i64"))
    check(state is None and "input_md5" in why and "idb" in why, "another input refused: %r" % why)
    io.write_json_atomic(part, body)   # an old checkpoint without identity
    state, why = io.load_checkpoint(part, ident)
    check(state is None and "identity" in why, "legacy checkpoint refused: %r" % why)
    io.write_json_atomic(part, dict(body, identity=ident, resume="4096"))
    state, why = io.load_checkpoint(part, ident)
    check(state is None and "resume" in why, "bad shape refused: %r" % why)
    Path(part).write_text('{"functions": [', encoding="utf-8")   # torn by an old in-place write
    state, why = io.load_checkpoint(part, ident)
    check(state is None and "unreadable" in why, "torn checkpoint refused: %r" % why)


class Func:
    def __init__(self, ea):
        self.start_ea = ea


class Var:
    def __init__(self, name):
        self.name = name


def stub_ida() -> dict:
    """Stub IDA modules: enough for ida_restore_symbols' restore() and export_symbols()."""
    mods = {n: mock.MagicMock(name=n) for n in
            ("ida_dirtree", "ida_funcs", "ida_hexrays", "ida_ida", "ida_name", "ida_typeinf", "idautils", "idc")}
    mods["ida_ida"].inf_get_min_ea = lambda: 0x140000000
    mods["ida_funcs"].get_func = lambda ea: Func(ea)
    mods["ida_funcs"].get_func_cmt = lambda f, rep: ""
    mods["idautils"].Functions = lambda: []
    mods["idc"].get_func_name = lambda ea: "Cmp_Fn%x" % ea
    mods["idc"].get_name = lambda ea: ""
    mods["idc"].get_cmt = lambda ea, rep: ""
    mods["ida_name"].set_name = lambda *a: True
    return mods


def test_restore_symbols(repo: Path, d: Path) -> None:
    mods = stub_ida()
    with mock.patch.dict(sys.modules, mods):
        rs = load("ida_restore_symbols_under_test", repo / "tools" / "ida_restore_symbols.py")
        rs.restore_types = lambda: None
        rs.restore_folders = lambda: None
        hr = mods["ida_hexrays"]
        cf = mock.MagicMock()
        cf.get_lvars.return_value = [Var("v1"), Var("count")]
        hr.decompile = lambda ea: cf
        hr.restore_user_labels = lambda ea: None

        # A label-only record (no "lvars" key): restored without a KeyError (T02-F11).
        sidecar = d / "gw2_ida_symbols.json"
        doc = {"imagebase": 0x140000000,
               "functions": {"0x140001000": {"name": "Cmp_Labels", "comment": "", "labels": {"3": "loop"}}}}
        sidecar.write_text(json.dumps(doc), encoding="utf-8")
        check(rs.restore(str(sidecar)) is True, "label-only record restores")

        # Export with a decompilation that fails: the saved lvars and labels stay (T02-F11).
        doc = {"imagebase": 0x140000000,
               "functions": {"0x140001000": {"name": "Cmp_A", "comment": "", "lvars": {"1": "count"},
                                             "labels": {"3": "loop"}}}}
        sidecar.write_text(json.dumps(doc), encoding="utf-8")

        def fail(ea):
            raise RuntimeError("decompilation failed")
        hr.decompile = fail
        rs.export_symbols(str(sidecar))
        rec = json.loads(sidecar.read_text(encoding="utf-8"))["functions"]["0x140001000"]
        check(rec["lvars"] == {"1": "count"} and rec["labels"] == {"3": "loop"},
              "a failed decompilation keeps the backed-up maps: %r" % rec)

        # A successful one reflects what is there now (the label was removed deliberately).
        hr.decompile = lambda ea: cf
        rs.export_symbols(str(sidecar))
        rec = json.loads(sidecar.read_text(encoding="utf-8"))["functions"]["0x140001000"]
        check(rec["lvars"] == {"1": "count"} and rec["labels"] == {}, "a successful export refreshes: %r" % rec)
        check(sorted(p.name for p in d.iterdir()) == ["gw2_ida_symbols.json"], "no temporary file left")


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    repo, sandbox = Path(sys.argv[1]), Path(sys.argv[2]) / "ida_safe_io"
    shutil.rmtree(sandbox, ignore_errors=True)
    for sub in ("write", "checkpoint", "symbols"):
        (sandbox / sub).mkdir(parents=True)
    io = load("ida_safe_io", repo / "tools" / "ida_safe_io.py")
    test_write_json_atomic(io, sandbox / "write")
    test_checkpoint(io, sandbox / "checkpoint")
    test_restore_symbols(repo, sandbox / "symbols")
    shutil.rmtree(sandbox, ignore_errors=True)
    print("OK ida safe io")
    return 0


if __name__ == "__main__":
    sys.exit(main())
