"""Data-free tests for tools/unity/make_vpm.py's release safety (Unity 0.6.1 fix rounds 2 to 5).

    python -I -B test_make_vpm.py <repo root> <sandbox root>

- Private transfer profiles never ship: with ignored files directly in Editor/TransferTargets and in
  folders one and two levels below it, both the .zip and the .tgz hold exactly example.json (and its
  .meta) under TransferTargets, whatever git ignores.
- The same holds when the folder's letter case differs (editor/transfertargets, EDITOR/TransferTargets,
  editor/TRANSFERTARGETS, at three depths in the package): only a file named exactly example.json ships
  from it, and no archive member, in either format, holds a profile's bytes.
- A rejected rebuild leaves the last good upload set alone: rebuilding a version already in the listing
  with other bytes fails, and the archives in --out and the listing keep their bytes, with no staging
  folder left behind; --verify still passes on them.
- Putting the new files in place (fix round 4) never moves or deletes a file the run did not make:
  - a destination that is a folder (with a file in it), read-only, or (Windows) held open by another
    process is refused before anything changes; every byte in --out, the listing and the folder stays;
  - an identical rebuild replaces nothing (a CRLF listing keeps its bytes), so a read-only listing or
    archive does not block it, twice; a destination that cannot even be read is refused too;
  - unrelated vpm.json.old / vpm.json.tmp / *.old files and a foreign .make_vpm-* folder survive a
    listing build, an archive-only build and a failed one;
  - a replacement that fails (hidden --fail-replace N) or a Ctrl+C just after one (hidden
    --interrupt-after N, every position) stops the run non-zero: each destination then holds its old or
    its new bytes (none missing), the report names which, the staging folder is kept, every
    pre-existing file is still there, and --verify fails once any file is new; a plain rerun completes
    the set and the kept staging folder is left alone. The listing goes last: stopped before it, the old
    listing stays, --verify fails, and the rerun replaces just the listing.
- Fix round 5: the destination checks only look. On Windows a listing saved as VPM.JSON (given as
  vpm.json) and an archive whose name is in upper case keep that exact directory-entry name through an
  identical rebuild, a rejected rebuild and a refused archive-only run.
- --verify wants complete, consistent outputs: zips alone pass, but one tarball without the other (a run
  that failed before the second tarball, or was interrupted after the first) fails until a rerun; a
  tarball whose member leaves the package/ root, holds a name twice, has a folder where the zip has a
  file, or other bytes, fails.

It builds two synthetic packages (copies of the real package.json files, with dummy sources) under
<sandbox root>/make_vpm and never writes in the repository.
"""

from __future__ import annotations

import json
import os
import shutil
import stat
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

VERSION = "9.9.9"
SECRET = b"secret"           # in every dummy profile, never in an example


def check(cond: bool, what: str) -> None:
    if not cond:
        raise AssertionError(what)


def write(p: Path, text: str) -> None:
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(text, encoding="utf-8")


def make_vpm(repo: Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, "-I", "-B", str(repo / "tools" / "unity" / "make_vpm.py"), *args],
                          capture_output=True, text=True)


def profiles(t: Path) -> None:
    """A profile folder: the example, and dummy private profiles directly in it and one and two levels below."""
    write(t / "example.json", "{\"example\": true}\n")
    write(t / "guildstone.json", "{\"secret\": \"C:/Users/someone\"}\n")
    write(t / "private" / "local.json", "{\"secret\": 1}\n")
    write(t / "private" / "deeper" / "x.json", "{\"secret\": 2}\n")
    write(t / "other~" / "y.json", "{\"secret\": 3}\n")


def synthetic(repo: Path, src: Path) -> None:
    for folder in ("Castlemist", "CastlemistAvatar"):
        d = src / folder
        d.mkdir(parents=True)
        shutil.copy(repo / "tools" / "unity" / folder / "package.json", d / "package.json")
        write(d / "Editor" / "A.cs", "class A {}\n")
    profiles(src / "Castlemist" / "Editor" / "TransferTargets")


def profile_members(names: list[str]) -> list[str]:
    key = "Editor/TransferTargets"
    return sorted(n.rstrip("/") for n in names if key in n)


def members(out: Path, base: str) -> dict[str, bytes]:
    """name -> bytes of every member of <base>.zip and of <base>.tgz (prefixed zip: / tgz:)."""
    got = {}
    with zipfile.ZipFile(out / (base + ".zip")) as z:
        for n in z.namelist():
            got["zip:" + n.rstrip("/")] = z.read(n)
    with tarfile.open(out / (base + ".tgz")) as t:
        for m in t.getmembers():
            f = t.extractfile(m) if m.isfile() else None
            got["tgz:" + m.name[len("package/"):]] = f.read() if f else b""
    return got


def snapshot(*dirs_and_files: Path) -> dict[str, bytes]:
    """Every file (at any depth) under the folders given, and the files given, by path."""
    snap = {}
    for p in dirs_and_files:
        if p.is_dir():
            for q in sorted(p.rglob("*")):
                if q.is_file():
                    snap[str(q)] = q.read_bytes()
        elif p.exists():
            snap[str(p)] = p.read_bytes()
    return snap


def staging(box: Path, listing: Path) -> list[Path]:
    """What runs made and kept: staging folders next to --out, new listings next to the listing."""
    return sorted(set(box.glob(".make_vpm-*")) | set(listing.parent.glob("." + listing.name + ".make_vpm-*")))


def no_leftovers(box: Path, listing: Path, kept: list[Path] | None = None) -> None:
    left = [p for p in staging(box, listing) if p not in (kept or [])]
    check(not left, "left behind: %s" % left)


def changed(before: dict[str, bytes], after: dict[str, bytes]) -> list[str]:
    return sorted(k for k in set(after) | set(before) if after.get(k) != before.get(k))


def test_profiles_and_rejection(repo: Path, box: Path) -> None:
    src, out, listing = box / "src", box / "out", box / "vpm.json"
    synthetic(repo, src)
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", VERSION)
    check(r.returncode == 0, "first build failed:\n" + r.stdout + r.stderr)

    want = ["Editor/TransferTargets", "Editor/TransferTargets.meta",
            "Editor/TransferTargets/example.json", "Editor/TransferTargets/example.json.meta"]
    with zipfile.ZipFile(out / ("com.castlemist.unity-%s.zip" % VERSION)) as z:
        got = profile_members(z.namelist())
    check(got == want, "zip profile members: %s" % got)
    with tarfile.open(out / ("com.castlemist.unity-%s.tgz" % VERSION)) as t:
        got = profile_members([n[len("package/"):] for n in t.getnames()])
    check(got == want, "tgz profile members: %s" % got)

    # Rebuild the same version with other bytes: refused, and nothing in --out or the listing changes.
    before = {p.name: p.read_bytes() for p in out.iterdir()}
    listing_before = listing.read_bytes()
    write(src / "Castlemist" / "Editor" / "A.cs", "class A { int changed; }\n")
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", VERSION)
    check(r.returncode != 0 and "never rewrite a released version" in r.stderr, "changed rebuild accepted:\n" + r.stdout + r.stderr)
    after = {p.name: p.read_bytes() for p in out.iterdir()}
    check(after == before, "a failed rebuild changed --out: %s" % sorted(n for n in after if after.get(n) != before.get(n)))
    check(listing.read_bytes() == listing_before, "a failed rebuild changed the listing")
    no_leftovers(box, listing)
    write(src / "Castlemist" / "Editor" / "A.cs", "class A {}\n")
    r = make_vpm(repo, "--src", str(src), "--verify", str(listing), str(out), "--version", VERSION)
    check(r.returncode == 0, "verify after the failed rebuild:\n" + r.stdout + r.stderr)

    # The same bytes again: accepted, a no-op on the listing.
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", VERSION)
    check(r.returncode == 0 and "already up to date" in r.stdout, "identical rebuild:\n" + r.stdout + r.stderr)
    check(listing.read_bytes() == listing_before, "identical rebuild changed the listing")
    no_leftovers(box, listing)
    entry = json.loads(listing_before)["packages"]["com.castlemist.unity"]["versions"][VERSION]
    check(entry["version"] == VERSION, "listing entry")


def test_profile_case(repo: Path, box: Path) -> None:
    """Fix round 3: the profile folder in other letter cases, at three depths, is pruned in both formats."""
    src, out = box / "src", box / "out"
    for folder in ("Castlemist", "CastlemistAvatar"):
        d = src / folder
        d.mkdir(parents=True)
        shutil.copy(repo / "tools" / "unity" / folder / "package.json", d / "package.json")
        write(d / "Editor" / "A.cs", "class A {}\n")
    variants = ["Editor/transfertargets", "Sub/EDITOR/TransferTargets", "A/B/editor/TRANSFERTARGETS"]
    for v in variants:
        profiles(src / "Castlemist" / v)
    # Only a file named exactly example.json ships (alone in its folder: on Windows it would be example.json).
    odd = "C/Editor/transferTargets"
    write(src / "Castlemist" / odd / "Example.json", "{\"secret\": \"not exactly example.json\"}\n")
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--no-listing", "--version", VERSION)
    check(r.returncode == 0, "case build failed:\n" + r.stdout + r.stderr)
    got = members(out, "com.castlemist.unity-%s" % VERSION)
    for fmt in ("zip", "tgz"):
        names = sorted(n[4:] for n in got if n.startswith(fmt + ":"))
        # On disk the folders keep the spelling they were made with (a case-insensitive file system included).
        found = sorted(n for n in names if "transfertargets" in n.casefold())
        want = sorted([x for v in variants for x in (v, v + ".meta", v + "/example.json", v + "/example.json.meta")]
                      + [odd, odd + ".meta"])
        check(found == want, "%s profile members in other cases: %s" % (fmt, found))
    leaks = sorted(n for n, data in got.items() if SECRET in data)
    check(not leaks, "profile bytes shipped: %s" % leaks)


def run_set(repo: Path, src: Path, out: Path, listing: Path | None, *args: str) -> subprocess.CompletedProcess:
    where = ["--listing", str(listing)] if listing else ["--no-listing"]
    return make_vpm(repo, "--src", str(src), "--out", str(out), *where, "--version", VERSION, *args)


def test_promotion(repo: Path, box: Path) -> None:
    """Fix round 4: refused destinations, identical rebuilds, and a promotion that stops partway."""
    src, out, listing = box / "src", box / "out", box / "vpm.json"
    synthetic(repo, src)
    r = run_set(repo, src, out, listing)
    check(r.returncode == 0, "first build failed:\n" + r.stdout + r.stderr)
    # The listing as a CRLF checkout has it (core.autocrlf): a rebuild that adds nothing leaves those bytes alone.
    listing.write_bytes(listing.read_bytes().replace(b"\n", b"\r\n"))
    first = snapshot(out, listing)
    check(len(first) == 5, "four archives and the listing: %s" % sorted(first))

    # Identical rebuilds replace nothing, so read-only files (the listing, an archive) do not block them, twice.
    os.chmod(listing, stat.S_IREAD)
    os.chmod(out / ("com.castlemist.unity-%s.zip" % VERSION), stat.S_IREAD)
    for _ in range(2):
        r = run_set(repo, src, out, listing)
        check(r.returncode == 0 and "0 file(s) replaced" in r.stdout, "identical rebuild, read-only:\n" + r.stdout + r.stderr)
        check(snapshot(out, listing) == first, "identical rebuild changed something")
        no_leftovers(box, listing)
    # A new version with the listing read-only: refused, nothing changed, and the run's own new listing is gone.
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", "9.9.8")
    check(r.returncode == 1 and "read-only" in r.stderr and "Traceback" not in r.stderr, "read-only listing:\n" + r.stdout + r.stderr)
    check(snapshot(out, listing) == first, "read-only listing refusal changed: %s" % changed(first, snapshot(out, listing)))
    no_leftovers(box, listing)

    # Other bytes in both packages, archive-only (as the unity_packages target runs it): each archive changes.
    write(src / "Castlemist" / "Editor" / "A.cs", "class A { int core; }\n")
    write(src / "CastlemistAvatar" / "Editor" / "A.cs", "class A { int avatar; }\n")

    # A read-only archive that would change is refused up front: nothing changes.
    r = run_set(repo, src, out, None)
    check(r.returncode != 0 and "read-only" in r.stderr and "nothing changed" in r.stderr, "read-only refused:\n" + r.stdout + r.stderr)
    check(snapshot(out, listing) == first, "read-only refusal changed: %s" % changed(first, snapshot(out, listing)))
    no_leftovers(box, listing)
    for p in (listing, out / ("com.castlemist.unity-%s.zip" % VERSION)):
        os.chmod(p, stat.S_IREAD | stat.S_IWRITE)

    # A destination held open by another process (Windows): refused before anything changes.
    if os.name == "nt":
        for locked in ("com.castlemist.unity-%s.zip" % VERSION, "com.castlemist.avatar-%s.zip" % VERSION):
            with open(out / locked, "rb"):
                r = run_set(repo, src, out, None)
            check(r.returncode != 0 and "held open" in r.stderr and "nothing changed" in r.stderr,
                  "%s locked: not refused:\n%s%s" % (locked, r.stdout, r.stderr))
            check(snapshot(out, listing) == first, "%s locked changed: %s" % (locked, changed(first, snapshot(out, listing))))
            no_leftovers(box, listing)
        # Held open with no sharing at all (it cannot even be read): refused the same way, no traceback.
        import ctypes
        from ctypes import wintypes
        create = ctypes.windll.kernel32.CreateFileW
        create.restype = wintypes.HANDLE
        create.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID, wintypes.DWORD,
                           wintypes.DWORD, wintypes.HANDLE]
        h = create(str(out / ("com.castlemist.unity-%s.tgz" % VERSION)), 0x80000000, 0, None, 3, 0x80, None)
        check(h not in (None, wintypes.HANDLE(-1).value), "exclusive open failed")
        try:
            r = run_set(repo, src, out, None)
        finally:
            ctypes.windll.kernel32.CloseHandle(h)
        check(r.returncode == 1 and "cannot be read" in r.stderr and "nothing changed" in r.stderr and "Traceback" not in r.stderr,
              "exclusive lock: not refused:\n%s%s" % (r.stdout, r.stderr))
        check(snapshot(out, listing) == first, "exclusive lock changed: %s" % changed(first, snapshot(out, listing)))
        no_leftovers(box, listing)
    else:
        print("SKIP make_vpm locked destination (Windows only)")

    # A failure at replacement n (of 4) or a Ctrl+C just after it: stops, each file old or new, staging kept,
    # --verify fails; the rerun completes the set and leaves the kept folder alone.
    names = sorted(Path(k).name for k in first if Path(k).parent == out)
    order = ["com.castlemist.unity-%s%s" % (VERSION, e) for e in (".tgz", ".zip")] + \
            ["com.castlemist.avatar-%s%s" % (VERSION, e) for e in (".tgz", ".zip")]
    check(sorted(order) == names, "archive names %s" % names)
    base = snapshot(out, listing)
    new = None
    for how in ("--fail-replace", "--interrupt-after"):
        for n in range(1, 5):
            r = run_set(repo, src, out, None, how, str(n))
            want_code = 130 if how == "--interrupt-after" else 1
            check(r.returncode == want_code and "Nothing was undone" in r.stderr, "%s %d:\n%s%s" % (how, n, r.stdout, r.stderr))
            after = snapshot(out, listing)
            done = n if how == "--interrupt-after" else n - 1
            for i, name in enumerate(order):
                key = str(out / name)
                check(key in after, "%s %d: %s missing" % (how, n, name))
                if i < done:
                    check(after[key] != base[key] and "NEW" in r.stderr and key in r.stderr, "%s %d: %s not new" % (how, n, name))
                else:
                    check(after[key] == base[key], "%s %d: %s not old" % (how, n, name))
            check(("old (unchanged)" in r.stderr) == (done < 4), "%s %d: report\n%s" % (how, n, r.stderr))
            kept = staging(box, listing)
            check(len(kept) == 1 and kept[0].is_dir(), "%s %d: staging kept: %s" % (how, n, kept))
            v = make_vpm(repo, "--src", str(src), "--verify", str(listing), str(out), "--version", VERSION)
            # Nothing in yet: the old set still matches. Anything in: it no longer does.
            check((v.returncode != 0) == (done > 0), "%s %d: --verify %d:\n%s%s" % (how, n, v.returncode, v.stdout, v.stderr))
            # The rerun puts in what is missing; the kept folder (this test's "inspection") is left alone.
            inside = snapshot(kept[0])
            r = run_set(repo, src, out, None)
            check(r.returncode == 0, "%s %d rerun:\n%s%s" % (how, n, r.stdout, r.stderr))
            check(kept[0].is_dir() and snapshot(kept[0]) == inside,"%s %d: rerun touched the kept staging folder" % (how, n))
            after = snapshot(out, listing)
            new = new or after
            check(after == new and all(after[str(out / x)] != base[str(out / x)] for x in order), "%s %d: rerun set" % (how, n))
            shutil.rmtree(kept[0])          # inspected
            for name in order:              # back to the old set for the next position
                (out / name).write_bytes(base[str(out / name)])
            no_leftovers(box, listing)

    # With the listing, a new version: the listing goes last; stopping before it leaves the old listing.
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", "9.9.10",
                 "--interrupt-after", "4")
    check(r.returncode == 130 and str(listing) in r.stderr, "listing last:\n" + r.stdout + r.stderr)
    check(listing.read_bytes() == base[str(listing)], "listing replaced before the archives were all in")
    kept = staging(box, listing)
    check(len(kept) == 2, "staging folder and new listing kept: %s" % kept)
    v = make_vpm(repo, "--src", str(src), "--verify", str(listing), str(out), "--version", "9.9.10")
    check(v.returncode != 0 and "not in the listing" in v.stderr, "--verify on a stopped listing:\n" + v.stdout + v.stderr)
    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", "9.9.10")
    check(r.returncode == 0 and "1 file(s) replaced" in r.stdout, "listing rerun:\n" + r.stdout + r.stderr)
    v = make_vpm(repo, "--src", str(src), "--verify", str(listing), str(out), "--version", "9.9.10")
    check(v.returncode == 0, "--verify after the rerun:\n" + v.stdout + v.stderr)
    check(all(p.exists() for p in kept), "the rerun removed a kept file")


def test_foreign_files(repo: Path, box: Path) -> None:
    """Fix round 4, the reviewer's cases: files and folders the run did not make are never moved or deleted."""
    src, out, listing = box / "src", box / "out", box / "vpm.json"
    synthetic(repo, src)
    r = run_set(repo, src, out, listing)
    check(r.returncode == 0, "first build failed:\n" + r.stdout + r.stderr)
    core = out / ("com.castlemist.unity-%s.zip" % VERSION)
    foreign = {Path(str(listing) + ".old"): b"someone's backup", Path(str(listing) + ".tmp"): b"someone's temp",
               Path(str(core) + ".old"): b"an old zip", box / ".make_vpm-theirs" / "notes.txt": b"not ours"}
    for p, data in foreign.items():
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)

    def intact(what: str) -> None:
        for p, data in foreign.items():
            check(p.exists() and p.read_bytes() == data, "%s: %s gone or changed" % (what, p))

    r = make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", "9.9.10")
    check(r.returncode == 0 and "added" in r.stdout, "listing build:\n" + r.stdout + r.stderr)
    intact("listing build")
    # Archive-only runs with the listing path given too (as with the default docs/vpm.json): its neighbours stay.
    for i, args in enumerate(([], ["--fail-replace", "2"], ["--interrupt-after", "1"])):
        write(src / "Castlemist" / "Editor" / "A.cs", "class A { int core%d; }\n" % i)    # each run replaces
        r = run_set(repo, src, out, None, "--listing", str(listing), *args)
        check(r.returncode == (0 if not args else 1 if args[0] == "--fail-replace" else 130),
              "archive-only %s:\n%s%s" % (args, r.stdout, r.stderr))
        intact("archive-only %s" % args)
        for k in staging(box, listing):
            if k.name != ".make_vpm-theirs":
                shutil.rmtree(k)
    no_leftovers(box, listing, [box / ".make_vpm-theirs"])

    # A folder (holding a file) at a destination, first and last in order, and at the listing: refused, untouched.
    write(src / "CastlemistAvatar" / "Editor" / "A.cs", "class A { int avatar; }\n")
    for name in ("com.castlemist.unity-%s.tgz" % VERSION, "com.castlemist.avatar-%s.zip" % VERSION, None):
        dest = out / name if name else listing
        moved = box / "aside"
        dest.rename(moved)
        write(dest / "notes.txt", "keep")
        before = snapshot(box)
        r = run_set(repo, src, out, None) if name else \
            make_vpm(repo, "--src", str(src), "--out", str(out), "--listing", str(listing), "--version", "9.9.11")
        check(r.returncode != 0 and "not a plain file" in r.stderr and "nothing changed" in r.stderr,
              "folder at %s:\n%s%s" % (dest.name, r.stdout, r.stderr))
        check(snapshot(box) == before, "folder at %s: changed %s" % (dest.name, changed(before, snapshot(box))))
        check((dest / "notes.txt").read_text(encoding="utf-8") == "keep", "notes")
        shutil.rmtree(dest)
        moved.rename(dest)
        no_leftovers(box, listing, [box / ".make_vpm-theirs"])
    intact("folders")


def tamper(tgz: Path, how: str) -> None:
    """Rewrites tgz with one member changed: moved out of package/, there twice, a file name ending in a slash, an empty file made a folder, or
    other bytes."""
    import io
    orig = tgz.read_bytes()
    with tarfile.open(fileobj=io.BytesIO(orig)) as t, tarfile.open(tgz, "w:gz") as out:
        for m in t.getmembers():
            data = t.extractfile(m).read() if m.isfile() else None
            if m.name == "package/Editor/Empty.txt" and how == "type":
                m.type, m.size, data = tarfile.DIRTYPE, 0, None     # no bytes either way: only the kind differs
            if m.name == "package/Editor/A.cs":
                if how == "root":
                    m.name = "another/Editor/A.cs"
                elif how == "slash":
                    m.name = "package/Editor/A.cs/"    # still a regular file: the slash must not be dropped
                elif how == "duplicate":
                    out.addfile(m, io.BytesIO(b"x" * len(data)))
                elif how == "data":
                    data = b"x" * len(data)
            out.addfile(m, io.BytesIO(data) if data is not None else None)


def test_names_and_sets(repo: Path, box: Path) -> None:
    """Fix round 5: checks that never rename, and --verify on partial and altered sets."""
    src, out, listing = box / "src", box / "out", box / "vpm.json"
    synthetic(repo, src)
    write(src / "Castlemist" / "Editor" / "Empty.txt", "")
    r = run_set(repo, src, out, listing)
    check(r.returncode == 0, "first build failed:\n" + r.stdout + r.stderr)
    core, avatar = "com.castlemist.unity-%s" % VERSION, "com.castlemist.avatar-%s" % VERSION
    verify = lambda: make_vpm(repo, "--src", str(src), "--verify", str(listing), str(out), "--version", VERSION)

    if os.name == "nt":
        # The listing saved as VPM.JSON, given as vpm.json: an identical and a rejected rebuild keep that name.
        listing.rename(box / "VPM.JSON")
        names = lambda: (sorted(os.listdir(box)), sorted(os.listdir(out)))
        before, first = names(), snapshot(out, listing)
        r = run_set(repo, src, out, listing)
        check(r.returncode == 0 and "0 file(s) replaced" in r.stdout, "identical, VPM.JSON:\n" + r.stdout + r.stderr)
        check(names() == before and snapshot(out, listing) == first, "identical rebuild renamed: %s" % (names(),))
        write(src / "Castlemist" / "Editor" / "A.cs", "class A { int changed; }\n")
        r = run_set(repo, src, out, listing)
        check(r.returncode == 1 and "never rewrite a released version" in r.stderr, "rejected, VPM.JSON:\n" + r.stdout + r.stderr)
        check(names() == before and snapshot(out, listing) == first, "rejected rebuild renamed: %s" % (names(),))
        # Archive-only: an upper-case core zip that would change, a read-only avatar zip: refused, no name changes.
        write(src / "CastlemistAvatar" / "Editor" / "A.cs", "class A { int changed; }\n")
        (out / (core + ".zip")).rename(out / (core + ".zip").upper())
        os.chmod(out / (avatar + ".zip"), stat.S_IREAD)
        before, first = names(), snapshot(out, listing)
        try:
            r = run_set(repo, src, out, None)
        finally:
            os.chmod(out / (avatar + ".zip"), stat.S_IREAD | stat.S_IWRITE)
        check(r.returncode == 1 and "read-only" in r.stderr and "nothing changed" in r.stderr, "refused:\n" + r.stdout + r.stderr)
        check(names() == before and snapshot(out, listing) == first, "refused run renamed: %s" % (names(),))
        (out / (core + ".zip").upper()).rename(out / (core + ".zip"))
        (box / "VPM.JSON").rename(listing)
        for folder in ("Castlemist", "CastlemistAvatar"):
            write(src / folder / "Editor" / "A.cs", "class A {}\n")
    else:
        print("SKIP make_vpm letter case of names (Windows only)")

    # Zips alone (a manual upload) pass. A rerun that stops after the first tarball leaves one without the other:
    # --verify fails until a plain rerun puts in the second.
    for t in (core, avatar):
        (out / (t + ".tgz")).unlink()
    v = verify()
    check(v.returncode == 0, "zip-only set:\n" + v.stdout + v.stderr)
    for how in (("--fail-replace", "2"), ("--interrupt-after", "1")):
        r = run_set(repo, src, out, listing, *how)
        check(r.returncode != 0 and (out / (core + ".tgz")).exists() and not (out / (avatar + ".tgz")).exists(),
              "%s:\n%s%s" % (how, r.stdout, r.stderr))
        v = verify()
        check(v.returncode == 1 and avatar + ".tgz is not in" in v.stderr, "%s: partial set passed:\n%s%s" % (how, v.stdout, v.stderr))
        for k in staging(box, listing):
            shutil.rmtree(k)
        r = run_set(repo, src, out, listing)
        check(r.returncode == 0 and verify().returncode == 0, "%s rerun:\n%s%s" % (how, r.stdout, r.stderr))
        (out / (core + ".tgz")).unlink()
        (out / (avatar + ".tgz")).unlink()
    r = run_set(repo, src, out, listing)
    check(r.returncode == 0 and verify().returncode == 0, "full set:\n" + r.stdout + r.stderr)

    # Altered tarball members: each one fails, and the restored tarball passes again.
    tgz = out / (core + ".tgz")
    orig = tgz.read_bytes()
    for how, said in (("root", "not under package/"), ("duplicate", "there twice"), ("slash", "not a plain path"),
                      ("type", "hold different files"),
                      ("data", "hold different files")):
        tamper(tgz, how)
        v = verify()
        check(v.returncode == 1 and said in v.stderr and "Traceback" not in v.stderr, "%s passed:\n%s%s" % (how, v.stdout, v.stderr))
        tgz.write_bytes(orig)
    check(verify().returncode == 0, "restored tarball")
    no_leftovers(box, listing)


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    root = Path(sys.argv[2]).resolve() / "make_vpm"
    repo = Path(sys.argv[1]).resolve()
    shutil.rmtree(root, ignore_errors=True)
    try:
        for name, fn in (("profiles", test_profiles_and_rejection), ("case", test_profile_case),
                         ("promotion", test_promotion), ("foreign", test_foreign_files),
                         ("names", test_names_and_sets)):
            box = root / name
            box.mkdir(parents=True)
            fn(repo, box)
    finally:
        shutil.rmtree(root, ignore_errors=True)
    print("OK make_vpm")
    return 0


if __name__ == "__main__":
    sys.exit(main())
