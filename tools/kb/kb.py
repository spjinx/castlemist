"""Castlemist knowledge vault tool (no AI, deterministic).

The Obsidian vault root is `docs/`. Notes are Markdown with YAML properties.
Schema and rules: docs/kb/README.md.

Usage (from the repository root):
  python tools/kb/kb.py validate          # schema, ids, links, code refs; exit 1 on errors
  python tools/kb/kb.py index             # regenerate the note lists inside topic hubs
  python tools/kb/kb.py migrate           # one-time: add kb properties to legacy notes
  python tools/kb/kb.py new <type> <id> [--topics a,b] [--title "..."]
                                          # create a note from docs/kb/templates/<type>.md

Standard library only. Properties use a YAML subset: `key: value`, quoted
strings, inline lists (`[a, "b, c"]`: commas inside quotes do not split),
block lists (`- item`, or `- k: v` maps) and nested maps (kept as opaque
text). A key given twice (at the top level or inside one `- k: v` item) is an
error. Unquoted `null`, `Null`, `NULL`, `~` and an empty value are null; quoted
they are the literal text. Files are read as UTF-8 with an optional BOM.
"""
from __future__ import annotations

import datetime as _dt
import os
import posixpath
import re
import sys
import urllib.parse

import json

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
VAULT = os.path.join(REPO, "docs")
KB = os.path.join(VAULT, "kb")
SKIP_DIRS = {".obsidian", "assets", "templates"}

TOPICS = {
    "archive-structures", "binary-formats", "chunk-definitions", "unknown-fields",
    "asset-dependencies", "character-assembly", "skeletons-rigs", "animation",
    "professions-skills", "equipment", "materials-shaders", "textures", "particles",
    "visual-effects", "audio", "terrain-world", "unity", "blender", "vrchat-avatars",
    "vrchat-worlds", "performance", "experiments", "engineering-decisions", "backlog",
    "tooling",
}
TYPES = {"research", "topic", "experiment", "sample", "unknown-field", "decision",
         "question", "plan", "spec", "guide"}
ENUMS = {
    "confidence": {"unassessed", "low", "medium", "high", "confirmed"},
    "validation": {"unassessed", "unvalidated", "partially-validated", "validated", "refuted"},
    "status": {"open", "hypothesis", "resolved", "planned", "running", "done", "abandoned",
               "proposed", "accepted", "superseded", "active"},
    "priority": {"high", "medium", "low"},
}
REQUIRED = {
    "*": ["id", "type", "topics"],
    "research": ["confidence", "validation", "provenance", "implementation", "samples"],
    "experiment": ["status", "date", "samples"],
    "sample": ["archive_ids", "kind"],
    "unknown-field": ["format", "field", "status", "confidence"],
    "decision": ["status"],
    "question": ["status", "priority"],
}
# Property shapes. A required property must also be non-empty, except the lists in MAY_BE_EMPTY
# ("none yet" is meaningful there: `samples: []`).
SCALARS = {"id", "type", "title", "confidence", "validation", "status", "priority", "date", "kind",
           "format", "field", "adr", "updated", "hardware", "name", "description"}
LISTS = {"topics", "provenance", "implementation", "samples", "archive_ids", "used_by", "aliases", "tags"}
MAY_BE_EMPTY = {"implementation", "samples", "used_by"}
# Vault pages outside the knowledge schema (guides and indexes kept as plain Markdown), relative to
# the vault. Every other note must start with properties; these only warn.
EXEMPT = {
    "README.md", "architecture.md", "building.md", "generating-data.md", "getting-started.md",
    "struct-template.md", "testing.md", "troubleshooting.md", "using-castlemist.md",
    "research/README.md",
    # the Unity user guide (docs/unity/)
    "unity/README.md", "unity/animation.md", "unity/avatars.md", "unity/models.md", "unity/shaders.md",
    "unity/troubleshooting.md", "unity/worlds.md",
}
# Folders whose every page is a plain guide too (one release-notes page per release).
EXEMPT_DIRS = ("release-notes/",)
# The user-guide site (mkdocs.yml): its folders and top pages are plain Markdown, not knowledge
# notes. A page there that does carry an id is still checked as a note.
GUIDE_DIRS = ("get-started/", "using/", "blender/", "unity/", "compatibility/", "cli/", "help/")
GUIDE_PAGES = {"index.md"}


def is_guide_page(vrel):
    return vrel in GUIDE_PAGES or vrel.startswith(GUIDE_DIRS)


ID_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")
FM_RE = re.compile(r"^---\r?\n(.*?)\r?\n---\r?\n", re.S)
WIKI_RE = re.compile(r"\[\[([^\]|#^]+)(?:[#^][^\]|]*)?(?:\|[^\]]*)?\]\]")
MDLINK_RE = re.compile(r"\[[^\]]*\]\(([^)\s]+)\)")
# A code path ends at its whole extension: `.cmake` is not `.c` + "make", `.cs` not `.c` + "s".
CODEREF_RE = re.compile(r"(?<![\w/.-])((?:src|include|tools|tests|cmake)/[\w./+-]+\."
                        r"(?:cmake|cpp|hpp|hlsl|json|shader|txt|ps1|cs|py|h|c))(?![\w+-]|\.\w)(?::(\d+))?")
CODE_RE = re.compile(r"```.*?```|`[^`\n]*`", re.S)
ALLOWLIST = os.path.join(KB, "known-broken.txt")
HUB_BEGIN, HUB_END = "<!-- kb:notes:begin -->", "<!-- kb:notes:end -->"


def notes():
    for root, dirs, files in os.walk(VAULT):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        for f in files:
            if f.endswith(".md"):
                yield os.path.join(root, f)


KEY_RE = re.compile(r"^([A-Za-z_][\w-]*):(?:\s+(.*?))?\s*$")


def split_flow(inner):
    """Splits a flow list's inside on the commas outside quotes and nested brackets."""
    parts, cur, quote, depth, i = [], [], None, 0, 0
    while i < len(inner):
        c = inner[i]
        if quote == '"':
            cur.append(c)
            if c == "\\" and i + 1 < len(inner):
                cur.append(inner[i + 1])
                i += 1
            elif c == '"':
                quote = None
        elif quote == "'":
            cur.append(c)  # '' inside a single-quoted scalar closes and reopens: same result
            if c == "'":
                quote = None
        elif c in "\"'":
            quote = c
            cur.append(c)
        elif c in "[{":
            depth += 1
            cur.append(c)
        elif c in "]}":
            depth -= 1
            cur.append(c)
        elif c == "," and depth == 0:
            parts.append("".join(cur))
            cur = []
        else:
            cur.append(c)
        i += 1
    if quote:
        raise ValueError(f"unterminated quote in [{inner}]")
    parts.append("".join(cur))
    return parts


NULLS = {"", "~", "null", "Null", "NULL"}  # YAML 1.2 core schema; quoted spellings stay strings


def scalar(v):
    v = v.strip()
    if v in NULLS:
        return None
    if v.startswith('"'):
        return json.loads(v)
    if v.startswith("'") and v.endswith("'") and len(v) >= 2:
        return v[1:-1].replace("''", "'")
    if v.startswith("[") and v.endswith("]"):
        inner = v[1:-1].strip()
        return [scalar(x) for x in split_flow(inner)] if inner else []
    return v


def parse_props(block):
    props, lines, i = {}, block.splitlines(), 0
    while i < len(lines):
        ln = lines[i]
        if not ln.strip() or ln.lstrip().startswith("#"):
            i += 1
            continue
        m = KEY_RE.match(ln)
        if not m:
            raise ValueError(f"line {i + 1}: expected 'key: value', got {ln!r}")
        key, val = m.group(1), m.group(2)
        if key in props:
            raise ValueError(f"line {i + 1}: duplicate key '{key}'")
        i += 1
        if val:
            props[key] = scalar(val)
            continue
        sub = []
        while i < len(lines) and (lines[i].startswith((" ", "\t")) or lines[i].startswith("- ") or not lines[i].strip()):
            sub.append((i + 1, lines[i]))
            i += 1
        items = [(n, x) for n, x in sub if x.strip()]
        if items and items[0][1].lstrip().startswith("- "):
            out = []
            for n, x in items:
                t = x.strip()
                if t.startswith("- "):
                    body = t[2:]
                    km = KEY_RE.match(body)
                    out.append({km.group(1): scalar(km.group(2) or "")} if km and not body.startswith('"') else scalar(body))
                elif out and isinstance(out[-1], dict):
                    km = KEY_RE.match(t)
                    if km:
                        if km.group(1) in out[-1]:
                            raise ValueError(f"line {n}: duplicate key '{km.group(1)}' in a '{key}' item")
                        out[-1][km.group(1)] = scalar(km.group(2) or "")
            props[key] = out
        else:
            props[key] = {"__raw__": "\n".join(x for _, x in items)} if items else None
    return props


def read(path):
    with open(path, encoding="utf-8-sig") as fh:  # a Windows editor's BOM is not part of the frontmatter
        text = fh.read()
    m = FM_RE.match(text)
    props = {}
    if m:
        try:
            props = parse_props(m.group(1))
        except (ValueError, json.JSONDecodeError) as e:
            props = {"__error__": str(e)}
    return text, props, (m.end() if m else 0)


def rel(path):
    return os.path.relpath(path, REPO).replace("\\", "/")


def vault_rel(path):
    return os.path.relpath(path, VAULT).replace("\\", "/")


def as_list(v):
    if v is None:
        return []
    return v if isinstance(v, list) else [v]


def is_empty(v):
    return v is None or v == [] or v == {} or (isinstance(v, str) and not v.strip())


def shape(v):
    return "list" if isinstance(v, list) else "map" if isinstance(v, dict) else "value"


def check_props(r, props, errors):
    """Shapes first, then required values, then the lookups (which need the right shapes)."""
    bad = set()
    for k, v in props.items():
        if k in SCALARS and isinstance(v, (list, dict)):
            errors.append(f"{r}: property '{k}' must be a single value, got a {shape(v)}")
            bad.add(k)
        elif k in LISTS and v is not None and not isinstance(v, list):
            errors.append(f"{r}: property '{k}' must be a list, got a {shape(v)}")
            bad.add(k)
    t = props.get("type") if "type" not in bad else None
    for k in REQUIRED["*"] + REQUIRED.get(t if isinstance(t, str) else None, []):
        if k not in props:
            errors.append(f"{r}: missing property '{k}'")
        elif k not in bad and is_empty(props[k]) and not (k in MAY_BE_EMPTY and props[k] == []):
            errors.append(f"{r}: property '{k}' is empty")
    if isinstance(t, str) and t.strip() and t not in TYPES:
        errors.append(f"{r}: unknown type '{t}'")
    for k in ("topics",):
        if k in bad:
            continue
        for tp in as_list(props.get(k)):
            if not isinstance(tp, str):
                errors.append(f"{r}: topic {tp!r} is not a name")
            elif tp not in TOPICS:
                errors.append(f"{r}: unknown topic '{tp}'")
    for k, enum_vals in ENUMS.items():
        v = props.get(k)
        if k not in bad and isinstance(v, str) and v.strip() and v not in enum_vals:
            errors.append(f"{r}: {k} '{v}' not in {sorted(enum_vals)}")
    if "implementation" not in bad:
        for ref in as_list(props.get("implementation")):
            path = str(ref).split(":")[0]
            if not os.path.exists(os.path.join(REPO, path)):
                errors.append(f"{r}: implementation ref '{ref}' does not exist")
    nid = props.get("id")
    return nid if "id" not in bad and not is_empty(nid) else None


_listings = {}


def exists_exact(path):
    """True when `path` exists with this exact letter case in every component (Windows and macOS
    match case-insensitively, the repository's other platforms do not)."""
    path = os.path.normpath(os.path.abspath(path))
    if not os.path.exists(path):
        return False
    while True:
        parent, name = os.path.split(path)
        if not name or parent == path:
            return True
        if parent not in _listings:
            try:
                _listings[parent] = set(os.listdir(parent))
            except OSError:
                return True
        if name not in _listings[parent]:
            return False
        path = parent


def vault_files():
    """Every file and folder of the vault (attachments too), vault-relative with forward slashes."""
    out = set()
    for root, dirs, files in os.walk(VAULT):
        dirs[:] = [d for d in dirs if d != ".obsidian"]
        for f in files + dirs:
            out.add(vault_rel(os.path.join(root, f)))
    return out


# ---------------------------------------------------------------- validate
def validate():
    errors, warnings = [], []
    stems, ids = {}, {}
    all_notes = list(notes())
    files = vault_files()
    files_lower = {}
    for f in files:
        files_lower.setdefault(f.lower(), []).append(f)
    note_keys = {}  # vault-relative path without .md, lower case -> notes
    for p in all_notes:
        stems.setdefault(os.path.splitext(os.path.basename(p))[0].lower(), []).append(p)
        note_keys.setdefault(vault_rel(p)[:-3].lower(), []).append(p)
    line_counts = {}
    allowed = set()
    if os.path.exists(ALLOWLIST):
        for ln in open(ALLOWLIST, encoding="utf-8-sig"):
            ln = ln.strip()
            if ln and not ln.startswith("#"):
                allowed.add(ln)
    used_allow = set()

    def err(msg):
        if msg in allowed:
            used_allow.add(msg)
        else:
            errors.append(msg)

    def file_lines(path):
        if path not in line_counts:
            try:
                with open(os.path.join(REPO, path), encoding="utf-8", errors="replace") as fh:
                    line_counts[path] = sum(1 for _ in fh)
            except OSError:
                line_counts[path] = -1
        return line_counts[path]

    def wikilink_targets(p, target):
        """Notes (or attachments) a wikilink names: a bare name by file stem, a path by vault path."""
        t = target.strip().replace("\\", "/")
        if t.lower().endswith(".md"):
            t = t[:-3]
        if "/" not in t:
            return stems.get(t.lower()) or files_lower.get(t.lower(), [])
        anchored = t.startswith(("./", "../", "/"))
        if t.startswith(("./", "../")):  # relative to the note
            key = posixpath.normpath(posixpath.join(posixpath.dirname(vault_rel(p)), t))
        else:  # rooted at the vault, or a partial path
            key = posixpath.normpath(t.lstrip("/"))
        key = key.lower()

        # An anchored path names one exact vault path. A partial path also matches (as Obsidian
        # resolves it) any vault path that ends with it at a folder boundary.
        def match(k):
            return k == key or (not anchored and k.endswith("/" + key))
        hits = [n for k, ns in note_keys.items() if match(k) for n in ns]
        if not hits:
            hits = [f for k, fs in files_lower.items() if match(k) for f in fs]
        return hits

    for exempt in sorted(EXEMPT):
        if exempt not in files:
            warnings.append(f"exempt page docs/{exempt} no longer exists (kb.py EXEMPT)")
    for p in all_notes:
        r = rel(p)
        text, props, body_at = read(p)
        if "__error__" in props:
            errors.append(f"{r}: YAML error: {props['__error__']}")
            continue
        guide = is_guide_page(vault_rel(p))
        if guide and "id" not in props:
            continue  # user-guide site page: plain Markdown (mkdocs front matter at most)
        if not props:
            if vault_rel(p) in EXEMPT or vault_rel(p).startswith(EXEMPT_DIRS):
                warnings.append(f"{r}: no properties (not part of the knowledge schema)")
            else:
                errors.append(f"{r}: no properties (every note but the exempt guide pages needs id, type and topics)")
        else:
            nid = check_props(r, props, errors)
            if nid is not None:
                if not isinstance(nid, str) or not ID_RE.match(nid):
                    errors.append(f"{r}: id '{nid}' is not kebab-case")
                elif nid in ids:
                    errors.append(f"{r}: duplicate id '{nid}' (also {ids[nid]})")
                else:
                    ids[nid] = r
        body = text[body_at:]
        linkable = CODE_RE.sub("", body)
        for target in WIKI_RE.findall(linkable):
            hits = wikilink_targets(p, target)
            if not hits:
                err(f"{r}: broken wikilink [[{target}]]")
            elif len(hits) > 1:
                warnings.append(f"{r}: ambiguous wikilink [[{target}]] -> {len(hits)} notes")
        for target in MDLINK_RE.findall(linkable):
            if re.match(r"^[a-z]+:", target) or target.startswith("#"):
                continue
            tpath = urllib.parse.unquote(target.split("#")[0])  # %20 and friends name real characters
            if not tpath:
                continue
            full = os.path.normpath(os.path.join(os.path.dirname(p), tpath))
            inside = vault_rel(full)
            ok = inside in files if not inside.startswith("../") else exists_exact(full)
            if not ok:
                err(f"{r}: broken link ({target})")
        if props.get("type") in ("plan", "spec"):
            continue  # dated snapshots: code moved on since they were written
        for path, line in CODEREF_RE.findall(body):
            n = file_lines(path)
            if n < 0:
                warnings.append(f"{r}: stale code reference {path} (file not found)")
            elif line and int(line) > n:
                warnings.append(f"{r}: stale code reference {path}:{line} (file has {n} lines)")
    for a in sorted(allowed - used_allow):
        warnings.append(f"known-broken.txt entry no longer needed: {a}")
    for w in warnings:
        print("WARN ", w)
    for e in errors:
        print("ERROR", e)
    print(f"{len(all_notes)} notes, {len(ids)} ids, {len(errors)} errors, {len(warnings)} warnings, "
          f"{len(used_allow)} allow-listed legacy breaks")
    return 1 if errors else 0


# ---------------------------------------------------------------- index
def index():
    by_topic = {t: [] for t in TOPICS}
    hubs = {}
    for p in notes():
        _, props, _ = read(p)
        if not props or "__error__" in props:
            continue
        if props.get("type") == "topic":
            for t in as_list(props.get("topics"))[:1]:
                hubs[t] = p
            continue
        title = props.get("title") or props.get("name") or os.path.splitext(os.path.basename(p))[0]
        for t in as_list(props.get("topics")):
            if isinstance(t, str) and t in by_topic:
                by_topic[t].append((p, props, str(title)))
    changed = 0
    for tid, hub in hubs.items():
        text = open(hub, encoding="utf-8").read()
        if HUB_BEGIN not in text:
            continue
        rows = ["| Note | Type | Confidence | Validation |", "|---|---|---|---|"]
        for p, props, title in sorted(by_topic.get(tid, []), key=lambda x: x[2].lower()):
            link = os.path.relpath(p, os.path.dirname(hub)).replace("\\", "/")
            rows.append(f"| [{title}]({link.replace(' ', '%20')}) | {props.get('type','')} | "
                        f"{props.get('confidence','')} | {props.get('validation','')} |")
        block = HUB_BEGIN + "\n_Generated by `tools/kb/kb.py index`; do not edit by hand._\n\n" + \
            "\n".join(rows) + "\n" + HUB_END
        new = re.sub(re.escape(HUB_BEGIN) + ".*?" + re.escape(HUB_END), lambda _: block, text, flags=re.S)
        if new != text:
            open(hub, "w", encoding="utf-8", newline="\n").write(new)
            changed += 1
    print(f"{len(hubs)} topic hubs, {changed} updated")
    return 0


# ---------------------------------------------------------------- migrate
KEYWORDS = [  # (regex on file name + description, topics)
    (r"particle", ["particles", "visual-effects"]),
    (r"skill-effect|class-fx|skillfx|evtc", ["professions-skills", "visual-effects"]),
    (r"shader|amat|material|uniform|draw-state|dxbc", ["materials-shaders"]),
    (r"atex|atep|texture|bc7|dds", ["textures"]),
    (r"dye", ["equipment", "materials-shaders"]),
    (r"armor|armour|skin", ["equipment"]),
    (r"skeleton|granny", ["skeletons-rigs"]),
    (r"anim|blend-tree", ["animation"]),
    (r"cloth", ["character-assembly"]),
    (r"mount", ["materials-shaders"]),
    (r"map-|terrain|sky|world|lighting|frame-pass|scene", ["terrain-world"]),
    (r"audio|asnd|abnk|bink|video", ["audio"]),
    (r"packfile|archive|method0|huff|filetypes|mft|decode-walkthrough", ["archive-structures", "binary-formats"]),
    (r"chat-?link|strs|text-pack|param-system|fvf|vertex|model-lods|lods", ["binary-formats"]),
    (r"unity|poiyomi", ["unity"]),
    (r"vrchat", ["vrchat-worlds"]),
    (r"emu|ghidra|ida|renderdoc|gw2index|gw2mcp|castlemist-app|login|net-crypto|cmp-img|symbol", ["tooling"]),
    (r"preview-render|render-asset|texture-upload", ["materials-shaders"]),
]


def guess_topics(name, desc):
    hay = f"{name} {desc}".lower()
    out = []
    for rx, ts in KEYWORDS:
        if re.search(rx, hay):
            for t in ts:
                if t not in out:
                    out.append(t)
    return out or ["binary-formats"]


def code_refs(body):
    seen = []
    for path, _ in CODEREF_RE.findall(body):
        if path not in seen and os.path.exists(os.path.join(REPO, path)):
            seen.append(path)
    return seen[:12]


def yaml_list(items):
    if not items:
        return " []"
    return "\n" + "\n".join(f"  - {i}" for i in items)


def migrate_one(p, ntype):
    """Adds the kb properties a legacy note lacks. The file's bytes stay as they were (its own
    frontmatter, body and line endings); only the missing keys are inserted after the opening `---`,
    in the file's line ending. Returns True when the file changed."""
    with open(p, "rb") as fh:
        raw = fh.read()
    text = raw.decode("utf-8")
    bom = "﻿" if text.startswith("﻿") else ""
    text = text[len(bom):]
    nl_m = re.search(r"\r?\n", text)
    nl = nl_m.group(0) if nl_m else "\n"
    m = FM_RE.match(text)
    props = {}
    if m:
        try:
            props = parse_props(m.group(1).replace("\r\n", "\n"))
        except (ValueError, json.JSONDecodeError) as e:
            print(f"skipped {rel(p)}: YAML error: {e}")
            return False
    if props.get("id"):
        return False
    f = os.path.basename(p)
    stem = os.path.splitext(f)[0]
    body = text[m.end():] if m else text
    desc = str(props.get("description", ""))
    h1 = re.search(r"^#\s+(.+?)\r?$", body, re.M)
    title = props.get("title") or (h1.group(1).strip() if h1 else stem)
    nid = (stem if ntype == "research" else f"{ntype}-{stem}").lower()
    nid = re.sub(r"[^a-z0-9-]+", "-", nid).strip("-")
    kb = [("id", f"id: {nid}"), ("type", f"type: {ntype}"),
          ("title", f"title: {json.dumps(str(title), ensure_ascii=False)}"),
          ("topics", f"topics:{yaml_list(guess_topics(stem, desc))}")]
    if ntype == "research":
        kb += [("confidence", "confidence: unassessed"), ("validation", "validation: unassessed"),
               ("provenance", "provenance:\n  - legacy research note (pre-vault); sources stated in the body"),
               ("implementation", f"implementation:{yaml_list(code_refs(body))}"), ("samples", "samples: []")]
    else:
        kb += [("status", "status: active")]
    kb_text = "".join(line + nl for key, entry in kb if key not in props for line in entry.split("\n"))
    if m:
        first = text.index("\n") + 1  # after the opening ---: the original frontmatter and body follow untouched
        new = text[:first] + kb_text + text[first:]
    else:
        new = "---" + nl + kb_text + "---" + nl + nl + text
    with open(p, "wb") as fh:
        fh.write((bom + new).encode("utf-8"))
    return True


def migrate():
    folders = {"research": "research", os.path.join("superpowers", "plans"): "plan",
               os.path.join("superpowers", "specs"): "spec"}
    done = 0
    for sub, ntype in folders.items():
        d = os.path.join(VAULT, sub)
        if not os.path.isdir(d):
            continue
        for f in sorted(os.listdir(d)):
            if not f.endswith(".md") or f == "README.md":
                continue
            if migrate_one(os.path.join(d, f), ntype):
                done += 1
    print(f"migrated {done} notes")
    return 0


# ---------------------------------------------------------------- new
def yaml_str(s):
    """A double-quoted YAML scalar (JSON's escapes are YAML's), safe for quotes, colons, #, backslashes."""
    return json.dumps(s, ensure_ascii=False)


def set_list(fm, key, items):
    """Replaces `key`'s whole value (inline or block list) in frontmatter text with `items`."""
    lines, out, i = fm.split("\n"), [], 0
    while i < len(lines):
        m = KEY_RE.match(lines[i])
        if m and m.group(1) == key:
            i += 1
            while i < len(lines) and lines[i] != "---" and (lines[i].startswith((" ", "\t", "- ")) or not lines[i].strip()):
                i += 1
            out.extend((f"{key}:" + yaml_list(items)).split("\n"))
            continue
        out.append(lines[i])
        i += 1
    return "\n".join(out)


def new(ntype, nid, topics, title):
    tpl = os.path.join(KB, "templates", f"{ntype}.md")
    if not os.path.exists(tpl):
        sys.exit(f"no template {rel(tpl)}")
    if not ID_RE.match(nid):
        sys.exit("id must be kebab-case")
    unknown = [t for t in topics if t not in TOPICS]
    if unknown:
        sys.exit(f"unknown topic(s) {', '.join(unknown)}; choose from {', '.join(sorted(TOPICS))}")
    title = title or nid
    if "\n" in title or "\r" in title:
        sys.exit("--title must be one line")
    folder = {"research": os.path.join(VAULT, "research"), "experiment": os.path.join(KB, "experiments"),
              "sample": os.path.join(KB, "samples"), "unknown-field": os.path.join(KB, "unknowns"),
              "question": os.path.join(KB, "backlog"), "decision": os.path.join(KB, "decisions")}.get(ntype, KB)
    out = os.path.join(folder, f"{nid}.md")
    if os.path.exists(out):
        sys.exit(f"{rel(out)} exists")
    with open(tpl, encoding="utf-8-sig") as fh:
        text = fh.read()
    m = FM_RE.match(text)
    fm, body = (text[:m.end()], text[m.end():]) if m else ("", text)
    today = _dt.date.today().isoformat()
    # The frontmatter gets the title as a quoted YAML string, the body the plain text (its heading).
    fm = fm.replace('"{{title}}"', yaml_str(title)).replace("{{title}}", yaml_str(title))
    fm = fm.replace("{{id}}", nid).replace("{{date}}", today)
    if topics:  # --topics replaces the template's topics; without it the template's defaults stay
        fm = set_list(fm, "topics", topics)
    body = body.replace("{{title}}", title).replace("{{id}}", nid).replace("{{date}}", today)
    if fm:
        props = parse_props(FM_RE.match(fm).group(1))
        if props.get("title") != title or (topics and props.get("topics") != topics):
            sys.exit("template frontmatter did not take the title / topics (kb.py new)")
    os.makedirs(folder, exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(fm + body)
    print(rel(out))
    return 0


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    cmd = argv[1]
    if cmd == "validate":
        return validate()
    if cmd == "index":
        return index()
    if cmd == "migrate":
        return migrate()
    if cmd == "new" and len(argv) >= 4:
        topics, title = [], ""
        rest = argv[4:]
        for i, a in enumerate(rest):
            if a == "--topics" and i + 1 < len(rest):
                topics = [t.strip() for t in rest[i + 1].split(",") if t.strip()]
            if a == "--title" and i + 1 < len(rest):
                title = rest[i + 1]
        return new(argv[2], argv[3], topics, title)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
