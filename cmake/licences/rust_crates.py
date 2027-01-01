"""Writes rust-crates.txt: the licence texts of the Rust libraries inside slint_cpp.dll.

Run it again when cmake/Slint.cmake changes Slint's version or features:

    python cmake/licences/rust_crates.py <slint source folder> [--features a,b,c]

The source folder is build/<preset>/_deps/slint-src after a build. cargo and the
libraries cargo fetched for that build must be on this PC; nothing is downloaded.
"""
import argparse
import os
import re
import subprocess
from collections import defaultdict
from pathlib import Path

FEATURES = "backend-winit,renderer-femtovg,renderer-software,accessibility,std"
HERE = Path(__file__).resolve().parent


def crates(slint: Path, features: str) -> list[tuple[str, str, str]]:
    """Name, version and licence of every library that is linked in."""
    run = subprocess.run(
        ["cargo", "tree", "--offline", "--locked", "-p", "slint-cpp", "-e", "normal", "--target", "x86_64-pc-windows-gnu",
         "--prefix", "none", "--no-default-features", "--features", features, "-f", "{p}|{l}"],
        cwd=slint, capture_output=True, text=True, encoding="utf-8", check=True)
    found = set()
    for line in run.stdout.splitlines():
        m = re.match(r"(\S+) v(\S+).*?\|(.*?)(?: \(\*\))?$", line)
        if m and "LicenseRef-Slint" not in m[3] and not re.search(r"\([A-Za-z]:|\(/", line):   # Slint's own parts: licenses/slint
            found.add(m.groups())
    return sorted(found)


def texts(folder: Path, licence: str) -> list[str]:
    files = [p for p in folder.rglob("*") if p.is_file() and len(p.relative_to(folder).parts) <= 2
             and re.search(r"licen[cs]e|copying|copyright|notice", p.name, re.I) and p.suffix.lower() in ("", ".md", ".txt", ".mit")]
    mit = [p for p in files if "mit" in p.name.lower()]
    if mit and re.search(r"MIT(\)?$| OR |/| / )|(OR |/)MIT", licence) and " AND " not in licence:
        files = mit   # it may be used under MIT alone
    return [p.read_text(encoding="utf-8", errors="replace").strip() for p in sorted(files)]


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("slint", type=Path)
    ap.add_argument("--features", default=FEATURES)
    a = ap.parse_args()
    home = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo"))
    listed, users, shown, bare = crates(a.slint, a.features), defaultdict(list), {}, []
    for name, version, licence in listed:
        folder = next(iter(home.glob(f"registry/src/*/{name}-{version}")), None)
        if folder is None:
            raise SystemExit(f"{name} {version} is not in {home}: build Slint first")
        got = texts(folder, licence)
        if not got:
            bare.append(f"{name} {version}")
        for text in got:
            key = re.sub(r"\W+", " ", text).lower()
            shown.setdefault(key, text)
            if f"{name} {version}" not in users[key]:
                users[key].append(f"{name} {version}")
    out = ["Libraries inside slint_cpp.dll", "",
           "Slint is written in Rust and has these libraries in it. Each one's licence is",
           "named here, and the texts follow. The Rust standard library is in it too:",
           "Copyright (c) The Rust Project Contributors, MIT or Apache-2.0.", ""]
    out += [f"  {n} {v}: {l}" for n, v, l in listed]
    if bare:
        out += ["", "These came without a text of their own. Their licence is one of those below:"]
        out += [f"  {b}" for b in bare]
    for key, text in shown.items():
        lines = [line.rstrip() for line in text.splitlines()]
        out += ["", "=" * 78, "For " + ", ".join(users[key]) + ":", "-" * 78, ""] + lines
    (HERE / "rust-crates.txt").write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(listed)} libraries, {len(shown)} texts, {len(bare)} without one")


if __name__ == "__main__":
    main()
