"""Fail if the built docs site leaks a local path or mentions an AI tool.

Usage: python tools/docs-site/scan_site.py [SITE_DIR]   (default: build/site)

Reads every text file of the built site (pages, the search index, sitemaps and the
theme's own files) and prints each hit as file:line: match. Exits 1 on any hit,
2 if the site folder is missing or empty.
"""

import os
import re
import sys

TEXT_EXT = {".html", ".htm", ".js", ".json", ".xml", ".txt", ".css", ".map", ".svg", ".md"}

# Backslashes may be doubled when escaped inside JSON (the search index). The example
# folder C:\Users\you is nobody's.
PATTERNS = [
    ("local path", re.compile(r"[A-Za-z]:(?:\\+|/)(?:Users(?!(?:\\+|/)you\b)|UnityProjects)\b", re.I)),
    ("AI mention", re.compile(r"\b(?:Claude|Codex|GPT|Anthropic|OpenAI|Co-Authored-By|AI agents?)\b", re.I)),
]


def main():
    site = sys.argv[1] if len(sys.argv) > 1 else os.path.join("build", "site")
    if not os.path.isdir(site):
        print(f"scan_site: no site folder at {site}")
        return 2
    checked = hits = 0
    for root, _, names in os.walk(site):
        for name in names:
            if os.path.splitext(name)[1].lower() not in TEXT_EXT:
                continue
            path = os.path.join(root, name)
            with open(path, encoding="utf-8", errors="replace") as f:
                lines = f.read().splitlines()
            checked += 1
            for n, line in enumerate(lines, 1):
                for label, rx in PATTERNS:
                    for m in rx.finditer(line):
                        hits += 1
                        print(f"{os.path.relpath(path, site)}:{n}: {label}: {m.group(0)}")
    if checked == 0:
        print(f"scan_site: no text files in {site}")
        return 2
    print(f"scan_site: {checked} files checked, {hits} hit(s)")
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main())
