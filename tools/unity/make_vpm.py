#!/usr/bin/env python3
"""Castlemist's Unity packages for release, in one command (2026-12-19, v0.6.1).

    python tools/unity/make_vpm.py [--out build/release/unity] [--version X.Y.Z]
                                   [--listing docs/vpm.json | --no-listing]
    python tools/unity/make_vpm.py --check docs/vpm.json

For tools/unity/Castlemist and tools/unity/CastlemistAvatar it writes, into --out:

  <name>-<version>.tgz   npm layout (everything under package/), for Package Manager's
                         "Add package from tarball..."
  <name>-<version>.zip   the package at the zip root, for VCC and ALCOM (VPM)

and adds <version> of each package to the VPM repository listing (default docs/vpm.json;
the docs site publishes it at https://spjinx.github.io/castlemist/vpm.json). A version
already in the listing is never rewritten: the same version with other bytes is an error.

Both archives hold the same files. The repository keeps no .meta files, so each file and
folder gets one with a fixed GUID, the MD5 of "<name>/<relative path>" (as the 0.6.0
tarballs did), so scenes keep their links across tarball and VPM installs and upgrades.
Folders ending in "~" (Tests~, ...) and existing .meta files are left out. Archives are
reproducible (sorted entries, fixed times, text files with LF line ends), so a rebuild of
the same commit gives the same zipSHA256 on Windows (CRLF checkout) and on CI (LF).

--verify LISTING DIR checks that DIR holds a complete, consistent set of outputs before you
upload the zips by hand: each package must have its <name>-<version>.zip in DIR and an entry
in the listing with that zip's zipSHA256. Tarballs are optional as a set (a manual zip-only
upload), but once either <name>-<version>.tgz is there both must be, and each must hold the
same files as its zip: the same names under package/, of the same kind (file or folder), with
the same bytes, each name once. A missing zip, a missing entry, another hash, one tarball
without the other or a tarball that differs (a run that stopped partway) is an error. The
version is the package.json one, or --version.

Transfer profiles: only Editor/TransferTargets/example.json ships. Your own profiles live
in <project>/UserSettings/Castlemist/TransferTargets and never go in a package; any other
file or folder (at any depth) under a TransferTargets folder is left out, whatever git ignores.
The folder is recognised in any letter case ("editor/transfertargets" is the same folder on
Windows, and to git with core.ignorecase); the example's own name must be exactly example.json.

Archives are built in a new staging folder next to --out (and, with the listing, the new listing in a
new temporary file next to it). Only when the listing accepts them are they put in place, each with one
os.replace, the listing last; a destination that already holds the same bytes is left alone. First every
destination is checked, and the run stops with nothing changed if one is not a plain file (a folder, say);
then each one that would change, and the run stops the same way if one is read-only or held open by another
program. The checks only look: they never rename or rewrite a file, so its name keeps its letter case. make_vpm.py never moves, renames or deletes a file it did
not make in this run: no backups, no .old files.

If a step still fails partway (a file locked after the check, Ctrl+C), the run is not undone. It exits non-zero,
lists which destinations now hold the new files and which still hold the old ones, and keeps the staging folder
and the new listing for inspection. Run it again once the cause is gone: it puts in what is still missing.
Until then --verify fails while the set is mixed (some files new, some old), since they no longer agree.

--check validates a listing: the fields VCC and vrc-get need, versions that match their
keys, https zip URLs, 64-hex zipSHA256, and vpmDependencies that the listing or VRChat
provides. Exits 1 on a problem.
"""

import argparse
import gzip
import hashlib
import io
import json
import os
import re
import shutil
import stat
import sys
import tarfile
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
PROFILES = ("editor", "transfertargets")    # Editor/TransferTargets, compared casefolded
ROOT = os.path.dirname(os.path.dirname(HERE))
PACKAGES = ["Castlemist", "CastlemistAvatar"]

REPO_ID = "com.spjinx.castlemist"
REPO_NAME = "Castlemist"
REPO_URL = "https://spjinx.github.io/castlemist/vpm.json"
REPO_AUTHOR = "spjinx"
DOWNLOAD = "https://github.com/spjinx/castlemist/releases/download/v{version}/{file}"

SEMVER = re.compile(r"^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?(\+[0-9A-Za-z.-]+)?$")
FIXED_TIME = (2020, 1, 1, 0, 0, 0)          # zip entries; the tarball uses the same moment
FIXED_EPOCH = 1577836800


def fail(msg):
    print("make_vpm: " + msg, file=sys.stderr)
    sys.exit(1)


def folder_meta(guid):
    return ("fileFormatVersion: 2\nguid: %s\nfolderAsset: yes\nDefaultImporter:\n  externalObjects: {}\n"
            "  userData: \n  assetBundleName: \n  assetBundleVariant: \n" % guid)


def file_meta(guid):
    return "fileFormatVersion: 2\nguid: %s\n" % guid


def package_json(src, version):
    """The package.json as shipped: version set, a core dependency pinned to it, url set."""
    with open(os.path.join(src, "package.json"), encoding="utf-8") as f:
        pkg = json.load(f)
    if version:
        pkg["version"] = version
    v = pkg["version"]
    if not SEMVER.match(v):
        fail("%s: version %r is not x.y.z" % (src, v))
    for deps in ("dependencies", "vpmDependencies"):
        if "com.castlemist.unity" in pkg.get(deps, {}):
            pkg[deps]["com.castlemist.unity"] = v
    pkg["url"] = DOWNLOAD.format(version=v, file="%s-%s.zip" % (pkg["name"], v))
    return pkg


def is_profiles(rel_dir):
    """True for an Editor/TransferTargets folder, at any depth and in any letter case."""
    return tuple(rel_dir.casefold().split("/")[-2:]) == PROFILES


def entries(src, name, pkg):
    """(relative path, bytes or None for a folder) for every shipped file and folder, sorted."""
    out = []
    for dirpath, dirnames, filenames in os.walk(src):
        rel_dir = os.path.relpath(dirpath, src).replace(os.sep, "/")
        profiles = is_profiles(rel_dir)
        # someone's own profiles (local paths) may sit in folders here too: never walked, never shipped
        dirnames[:] = [] if profiles else sorted(d for d in dirnames if not d.endswith("~"))
        if rel_dir != ".":
            out.append((rel_dir, None))
        for fn in sorted(filenames):
            if fn.endswith(".meta") or fn.endswith("~"):
                continue
            rel = fn if rel_dir == "." else rel_dir + "/" + fn
            if profiles and fn != "example.json":
                continue                 # someone's own profile (local paths): never shipped
            if rel == "package.json":
                data = (json.dumps(pkg, indent=2) + "\n").encode("utf-8")
            else:
                with open(os.path.join(dirpath, fn), "rb") as f:
                    data = f.read()
                # text (no NUL in the first 8000 bytes, as git decides) with CRLF: LF, as the repository has it
                if b"\0" not in data[:8000] and b"\r\n" in data:
                    data = data.replace(b"\r\n", b"\n")
            out.append((rel, data))
    files = []
    for rel, data in sorted(out, key=lambda e: e[0]):
        guid = hashlib.md5(("%s/%s" % (name, rel)).encode("utf-8")).hexdigest()
        if data is None:
            files.append((rel + "/", None))
            files.append((rel + ".meta", folder_meta(guid).encode("utf-8")))
        else:
            files.append((rel, data))
            files.append((rel + ".meta", file_meta(guid).encode("utf-8")))
    return files


def write_zip(path, files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for rel, data in files:
            info = zipfile.ZipInfo(rel, FIXED_TIME)
            info.create_system = 3          # unix, so the permissions below are read
            if data is None:
                info.external_attr = (0o40755 << 16) | 0x10
                z.writestr(info, b"")
            else:
                info.external_attr = 0o100644 << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
    data = buf.getvalue()
    with open(path, "wb") as f:
        f.write(data)
    return hashlib.sha256(data).hexdigest()


def write_tgz(path, files):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.PAX_FORMAT) as t:
        for rel, data in files:
            info = tarfile.TarInfo("package/" + rel.rstrip("/"))
            info.mtime = FIXED_EPOCH
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            if data is None:
                info.type = tarfile.DIRTYPE
                info.mode = 0o755
                t.addfile(info)
            else:
                info.size = len(data)
                info.mode = 0o644
                t.addfile(info, io.BytesIO(data))
    with open(path, "wb") as f:
        with gzip.GzipFile(filename="", mode="wb", fileobj=f, mtime=FIXED_EPOCH) as g:
            g.write(raw.getvalue())


def empty_listing():
    return {"name": REPO_NAME, "id": REPO_ID, "url": REPO_URL, "author": REPO_AUTHOR, "packages": {}}


def add_to_listing(listing, pkg, sha):
    entry = dict(pkg)
    entry["zipSHA256"] = sha
    versions = listing["packages"].setdefault(pkg["name"], {"versions": {}})["versions"]
    old = versions.get(pkg["version"])
    if old is not None:
        if old != entry:
            fail("%s %s is already in the listing with other contents; never rewrite a released version "
                 "(bump the version instead)" % (pkg["name"], pkg["version"]))
        return False
    versions[pkg["version"]] = entry
    return True


def check_listing(listing):
    problems = []
    for k in ("name", "id", "url", "packages"):
        if k not in listing:
            problems.append("listing has no %r" % k)
    if not isinstance(listing.get("packages"), dict):
        return problems + ["listing 'packages' is not an object"]
    provided = {}
    for name, p in listing["packages"].items():
        versions = p.get("versions") if isinstance(p, dict) else None
        if not isinstance(versions, dict) or not versions:
            problems.append("%s: no versions" % name)
            continue
        for ver, e in versions.items():
            where = "%s %s" % (name, ver)
            if e.get("name") != name:
                problems.append("%s: name is %r" % (where, e.get("name")))
            if e.get("version") != ver or not SEMVER.match(ver):
                problems.append("%s: version is %r" % (where, e.get("version")))
            for k in ("displayName", "description", "unity"):
                if not isinstance(e.get(k), str) or not e.get(k):
                    problems.append("%s: no %s" % (where, k))
            if not str(e.get("url", "")).startswith("https://") or not str(e.get("url", "")).endswith(".zip"):
                problems.append("%s: url %r is not an https .zip" % (where, e.get("url")))
            if not re.match(r"^[0-9a-f]{64}$", str(e.get("zipSHA256", ""))):
                problems.append("%s: zipSHA256 is not 64 lowercase hex" % where)
            for d, rng in (e.get("vpmDependencies") or {}).items():
                if not isinstance(rng, str) or not rng.strip():
                    problems.append("%s: vpmDependencies %s has no version" % (where, d))
            provided.setdefault(name, set()).add(ver)
    for name, p in listing["packages"].items():
        for ver, e in (p.get("versions") or {}).items():
            for d, rng in (e.get("vpmDependencies") or {}).items():
                if d.startswith("com.vrchat."):
                    continue             # VRChat's own listing has these
                if d not in provided:
                    problems.append("%s %s: needs %s, which no listing here provides" % (name, ver, d))
                elif SEMVER.match(rng) and rng not in provided[d]:
                    problems.append("%s %s: needs %s %s, not in the listing" % (name, ver, d, rng))
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "release", "unity"))
    ap.add_argument("--version", help="override the package.json versions (both packages)")
    ap.add_argument("--listing", default=os.path.join(ROOT, "docs", "vpm.json"))
    ap.add_argument("--no-listing", action="store_true", help="only write the archives")
    ap.add_argument("--src", default=HERE, help=argparse.SUPPRESS)   # the folder holding the packages (tests)
    ap.add_argument("--fail-replace", type=int, help=argparse.SUPPRESS)   # tests: that replacement (from 1) fails
    ap.add_argument("--interrupt-after", type=int, help=argparse.SUPPRESS)  # tests: Ctrl+C just after that one
    ap.add_argument("--check", metavar="LISTING", help="validate a listing and exit")
    ap.add_argument("--verify", nargs=2, metavar=("LISTING", "DIR"),
                    help="check the zips in DIR against the listing's zipSHA256 and exit")
    a = ap.parse_args()

    if a.verify:
        with open(a.verify[0], encoding="utf-8") as f:
            listing = json.load(f)
        bad, tgzs = [], []
        for folder in PACKAGES:
            pkg = package_json(os.path.join(a.src, folder), a.version)
            name, ver = pkg["name"], pkg["version"]
            file = "%s-%s.zip" % (name, ver)
            e = listing.get("packages", {}).get(name, {}).get("versions", {}).get(ver)
            path = os.path.join(a.verify[1], file)
            tgz = os.path.join(a.verify[1], "%s-%s.tgz" % (name, ver))
            tgzs.append(tgz)
            if e is None:
                bad.append("%s %s is not in the listing" % (name, ver))
            if not os.path.exists(path):
                bad.append("%s is not in %s" % (file, a.verify[1]))
            if e is None or not os.path.exists(path):
                continue
            with open(path, "rb") as f:
                sha = hashlib.sha256(f.read()).hexdigest()
            if sha != e.get("zipSHA256"):
                bad.append("%s: sha256 %s, listing says %s" % (file, sha, e.get("zipSHA256")))
            if e.get("url") != pkg["url"]:
                bad.append("%s %s: listing url %s, expected %s" % (name, ver, e.get("url"), pkg["url"]))
            if os.path.lexists(tgz):
                try:
                    if payload_zip(path) != payload_tgz(tgz):
                        bad.append("%s and %s hold different files (a run that stopped partway?)" % (file, os.path.basename(tgz)))
                except (ValueError, OSError, zipfile.BadZipFile, tarfile.TarError) as err:
                    bad.append("%s or %s: %s" % (file, os.path.basename(tgz), err))
        # Tarballs are all there or none is: one alone is a run that stopped partway.
        if any(os.path.lexists(t) for t in tgzs):
            bad += ["%s is not in %s, but %s is (a run that stopped partway?)"
                    % (os.path.basename(t), a.verify[1], ", ".join(os.path.basename(o) for o in tgzs if os.path.lexists(o)))
                    for t in tgzs if not os.path.lexists(t)]
        for b in bad:
            print("make_vpm: " + b, file=sys.stderr)
        if bad:
            fail("verify failed")
        print("make_vpm: %d zip(s) match the listing%s" % (len(PACKAGES), ", with their tarballs" if any(map(os.path.lexists, tgzs)) else ""))
        return

    if a.check:
        with open(a.check, encoding="utf-8") as f:
            problems = check_listing(json.load(f))
        for p in problems:
            print("make_vpm: " + p, file=sys.stderr)
        if problems:
            sys.exit(1)
        print("make_vpm: %s ok" % a.check)
        return

    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    stage = tempfile.mkdtemp(prefix=".make_vpm-", dir=os.path.dirname(out))   # same volume: os.replace moves
    mine = {"tmp": None, "started": False, "done": False}
    try:
        build(a, out, stage, mine)
    finally:
        # Only what this run made: its staging folder and its new listing, and only when nothing was put in place
        # yet or all of it was (then the listing file is gone). A promotion that stopped keeps both for inspection.
        if not mine["started"] or mine["done"]:
            shutil.rmtree(stage)
            if mine["tmp"] and os.path.exists(mine["tmp"]):
                os.remove(mine["tmp"])


def sha256(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def folder_name(name, is_folder):
    """A folder member may end in one slash; any other trailing slash stays, so add_member rejects the name."""
    return name[:-1] if is_folder and name.endswith("/") else name


def add_member(out, path, name, kind, data):
    """Adds one archive member, name relative to the package root, to out; ValueError on a name that is not a plain
    relative path or that is there twice (the comparison would otherwise see only one of them)."""
    parts = name.split("/")
    if not name or any(p in ("", ".", "..") for p in parts):
        raise ValueError("%s: member %r is not a plain path" % (os.path.basename(path), name))
    if name in out:
        raise ValueError("%s: member %r is there twice" % (os.path.basename(path), name))
    out[name] = (kind, data)


def payload_zip(path):
    """name -> (kind, bytes) of every member of a zip, its own root being the package root."""
    out = {}
    with zipfile.ZipFile(path) as z:
        for info in z.infolist():
            add_member(out, path, folder_name(info.filename, info.is_dir()), "folder" if info.is_dir() else "file",
                       b"" if info.is_dir() else z.read(info))
    return out


def payload_tgz(path):
    """name -> (kind, bytes) of every member of a tarball, all of them under the literal package/ root."""
    out = {}
    with tarfile.open(path) as t:
        for m in t.getmembers():
            if not m.name.startswith("package/"):
                raise ValueError("%s: member %r is not under package/" % (os.path.basename(path), m.name))
            kind = "file" if m.isfile() else "folder" if m.isdir() else "other (type %r)" % m.type
            add_member(out, path, folder_name(m.name[len("package/"):], m.isdir()), kind,
                       t.extractfile(m).read() if m.isfile() else b"")
    return out


def not_plain(dest):
    """True when something other than a plain file (a folder, a link) is at dest."""
    return os.path.lexists(dest) and (os.path.islink(dest) or not os.path.isfile(dest))


def held_open(dest):
    """Windows: the error text when another program has dest open so that it could not be replaced, else None.
    Asks for delete access with every kind of sharing and closes it again: nothing is renamed, deleted or written."""
    import ctypes
    from ctypes import wintypes
    create = ctypes.WinDLL("kernel32", use_last_error=True).CreateFileW
    create.restype = wintypes.HANDLE
    create.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID, wintypes.DWORD,
                       wintypes.DWORD, wintypes.HANDLE]
    DELETE, SHARE_ALL, OPEN_EXISTING = 0x00010000, 0x7, 3
    h = create(os.path.abspath(dest), DELETE, SHARE_ALL, None, OPEN_EXISTING, 0, None)
    if h is None or h == wintypes.HANDLE(-1).value:
        return ctypes.FormatError(ctypes.get_last_error()).strip()
    ctypes.windll.kernel32.CloseHandle(wintypes.HANDLE(h))
    return None


def unfit(dest):
    """Why dest cannot simply be replaced (None when it can): only a missing or a plain, writable, unlocked file can.
    Only looks: never renames, moves or writes dest."""
    if not os.path.lexists(dest):
        return None
    if not_plain(dest):
        return "is not a plain file"
    if not os.stat(dest).st_mode & stat.S_IWRITE:
        return "is read-only (clear the read-only flag)"
    if os.name == "nt":
        why = held_open(dest)
        if why:
            return "is held open by another program (%s)" % why
    return None


def promote(plan, fail_at=None, interrupt_after=None):
    """Puts each new file of plan ((new, dest, new sha256)) over its dest with os.replace, in order. Raises on a
    failure, leaving what was done. fail_at and interrupt_after (tests) make that replacement, counted from 1, fail,
    or raise KeyboardInterrupt just after it."""
    for n, (new, dest, _) in enumerate(plan, 1):
        if fail_at == n:
            raise OSError("simulated failure (--fail-replace %d) replacing %s" % (n, dest))
        os.replace(new, dest)
        if interrupt_after == n:
            raise KeyboardInterrupt


def report(plan, old_sha, stage, why):
    """What a promotion that stopped left behind, read from the files themselves (never from what was recorded)."""
    print("make_vpm: putting the new files in place stopped (%s). Nothing was undone; the destinations now hold:" % why,
          file=sys.stderr)
    for new, dest, sha in plan:
        try:
            now = sha256(dest) if os.path.isfile(dest) else None
        except OSError:
            now = "unreadable"
        state = ("NEW" if now == sha else "old (unchanged)" if now == old_sha[dest] and now is not None
                 else "not there yet" if now is None and old_sha[dest] is None else "MISSING" if now is None
                 else "other bytes")
        print("make_vpm:   %-15s %s%s" % (state, dest, "" if now == sha else "  (new file: %s)" % new), file=sys.stderr)
    print("make_vpm: kept for inspection: %s. Run make_vpm.py again once the cause is gone; until then --verify fails if any file is NEW."
          % stage, file=sys.stderr)


def listing_mode(path):
    """The mode a replaced listing keeps: the old one's, or a new file's under the umask."""
    if os.path.isfile(path):
        return stat.S_IMODE(os.stat(path).st_mode)
    mask = os.umask(0)
    os.umask(mask)
    return 0o666 & ~mask


def build(a, out, stage, mine):
    """Writes the archives into stage, checks the listing and every destination, then puts the new files in place.
    Records in mine the new listing file it makes ("tmp") and whether the promotion started and finished."""
    built = []
    for folder in PACKAGES:
        src = os.path.join(a.src, folder)
        pkg = package_json(src, a.version)
        files = entries(src, pkg["name"], pkg)
        base = "%s-%s" % (pkg["name"], pkg["version"])
        write_tgz(os.path.join(stage, base + ".tgz"), files)
        sha = write_zip(os.path.join(stage, base + ".zip"), files)
        n = sum(1 for _, d in files if d is not None and not _.endswith(".meta"))
        print("make_vpm: %s .tgz and .zip (%d files, zip sha256 %s)" % (base, n, sha))
        built.append((pkg, sha, base))
    if len({p["version"] for p, _, _ in built}) != 1:
        fail("the packages have different versions: " + ", ".join("%s %s" % (p["name"], p["version"]) for p, _, _ in built))

    dests = [(os.path.join(stage, base + ext), os.path.join(out, base + ext)) for _, _, base in built for ext in (".tgz", ".zip")]
    listing = None
    if not a.no_listing:
        if not_plain(a.listing):
            fail("%s is not a plain file; nothing changed" % a.listing)
        listing = empty_listing()
        if os.path.exists(a.listing):
            with open(a.listing, encoding="utf-8") as f:
                listing = json.load(f)
        added = [p["name"] for p, sha, _ in built if add_to_listing(listing, p, sha)]
        problems = check_listing(listing)
        if problems:
            fail("listing problems: " + "; ".join(problems))
        text = (json.dumps(listing, indent=2) + "\n").encode("utf-8")
        # Nothing added to a listing that is there: left as it is (whatever its line ends), never rewritten.
        if added or not os.path.isfile(a.listing):
            # a new file of this run's own, next to the listing (same volume), never under another name
            fd, mine["tmp"] = tempfile.mkstemp(prefix="." + os.path.basename(a.listing) + ".make_vpm-", suffix=".tmp",
                                               dir=os.path.dirname(os.path.abspath(a.listing)))
            with os.fdopen(fd, "wb") as f:
                f.write(text)
            # mkstemp makes it 0600 and the listing is published: the old mode, but always writable by this run
            os.chmod(mine["tmp"], listing_mode(a.listing) | stat.S_IWUSR)
            dests.append((mine["tmp"], a.listing))

    # Accepted. Only files that change are replaced, and only when every one of them can be.
    plan, old_sha, refused = [], {}, []
    for new, dest in dests:
        sha = sha256(new)
        try:
            old_sha[dest] = sha256(dest) if os.path.isfile(dest) else None
        except OSError as e:
            refused.append((dest, "cannot be read (%s)" % e.strerror))
            continue
        if old_sha[dest] != sha:
            plan.append((new, dest, sha))
    refused += [(dest, unfit(dest)) for _, dest, _ in plan if unfit(dest)]
    if refused:
        for dest, why in refused:
            print("make_vpm: %s %s" % (dest, why), file=sys.stderr)
        fail("cannot replace the file(s) above; nothing changed")
    mine["started"] = True
    try:
        promote(plan, a.fail_replace, a.interrupt_after)
    except BaseException as e:             # OSError, or Ctrl+C: say where it stopped, undo nothing, delete nothing
        tmp = mine["tmp"]
        report(plan, old_sha, stage + ((" and " + tmp) if tmp and os.path.exists(tmp) else ""),
               "interrupted" if isinstance(e, KeyboardInterrupt) else str(e))
        sys.exit(130 if isinstance(e, KeyboardInterrupt) else 1)
    mine["done"] = True
    if listing is not None:
        print("make_vpm: %s: %s" % (a.listing, ("added " + ", ".join(added)) if added else "already up to date"))
    print("make_vpm: %d file(s) replaced, %d already up to date" % (len(plan), len(dests) - len(plan)))


if __name__ == "__main__":
    main()
