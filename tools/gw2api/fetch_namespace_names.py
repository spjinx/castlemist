"""Fetch display names from the public, keyless GW2 API v2 as candidate content namespace words.

Usage: python -I tools/gw2api/fetch_namespace_names.py [--cache build/gw2api] [--offline]

Writes <cache>/raw/<endpoint>.json (the responses, reused on later runs) and
<cache>/gw2api-names.txt: distinct ASCII phrases, one per line, sorted, with no timestamp,
so the same responses always give the same bytes. tools/namespace_names/recover.py reads
that file with --words (see docs/research/gw2-content-namespaces.md).

One request per endpoint, each with ids=all, half a second apart: names of maps, stories,
achievement groups, professions, pets, mounts, dungeons, raids and the like. Every "name",
"region_name" and "continent_name" text in a response is taken.

No API key, no account data and a generic User-Agent. The fetched data stays out of the
repository: keep the cache under build/ or another ignored folder.
"""
import argparse
import json
import os
import re
import sys
import time
import urllib.error
import urllib.request

API = "https://api.guildwars2.com"
USER_AGENT = "Mozilla/5.0 (compatible; gw2-api-client)"
ENDPOINTS = tuple(f"v2/{name}?ids=all" for name in (
    "continents", "maps", "stories", "stories/seasons", "achievements/categories",
    "achievements/groups", "professions", "specializations", "races", "pets", "legends",
    "mounts/types", "mounts/skins", "dungeons", "raids", "masteries", "currencies", "titles",
    "gliders", "outfits", "minis", "finishers", "mailcarriers", "novelties", "emotes",
    "jadebots", "skiffs", "wvw/objectives", "wvw/abilities", "wvw/upgrades", "pvp/heroes",
    "pvp/ranks", "worlds", "guild/upgrades", "backstory/questions", "quests", "traits",
    "itemstats", "colors", "materials", "home/nodes", "home/cats",
))
NAME_KEYS = ("name", "region_name", "continent_name")
PAUSE_SECONDS = 0.5
MAX_PHRASE = 128


def http_get(path):
    request = urllib.request.Request(f"{API}/{path}", headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.read()


def cache_name(path):
    return re.sub(r"[^A-Za-z0-9]+", "_", path).strip("_") + ".json"


def load(path, cache, fetch, offline):
    """One endpoint's JSON, from <cache>/raw when present, otherwise fetched and stored."""
    raw = os.path.join(cache, "raw", cache_name(path))
    if not os.path.exists(raw):
        if offline:
            raise FileNotFoundError(f"{raw} is not cached and --offline was given")
        data = fetch(path)
        json.loads(data)  # Refuse to cache anything that is not JSON.
        if fetch is http_get:
            time.sleep(PAUSE_SECONDS)
        os.makedirs(os.path.dirname(raw), exist_ok=True)
        with open(raw + ".tmp", "wb") as fh:
            fh.write(data)
        os.replace(raw + ".tmp", raw)
    with open(raw, "rb") as fh:
        return json.loads(fh.read())


def names(documents):
    """Every name text in the endpoint documents, before splitting into phrases."""
    out = []

    def walk(node):
        if isinstance(node, dict):
            out.extend(v for k, v in node.items() if k in NAME_KEYS and isinstance(v, str))
            for value in node.values():
                walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)

    for document in documents.values():
        walk(document)
    return out


def phrases(name):
    """Split a display name into ASCII phrases: em-dash parts, without chapter numbers."""
    out = []
    for part in re.split(r"\s*[—–:]\s*", name):
        part = re.sub(r"^\d+\.\s*", "", part.strip())  # "1. Getting the Band Back Together"
        part = re.sub(r"\s+", " ", part)
        if part and len(part) <= MAX_PHRASE and all(" " <= ch <= "~" for ch in part):
            out.append(part)
    return out


def build(cache, fetch=http_get, offline=False):
    documents = {}
    for path in ENDPOINTS:
        try:
            documents[path] = load(path, cache, fetch, offline)
        except urllib.error.HTTPError as error:   # an endpoint the API no longer has
            print(f"skipped {path}: HTTP {error.code}", file=sys.stderr)
    found = sorted({p for n in names(documents) for p in phrases(n)})
    target = os.path.join(cache, "gw2api-names.txt")
    with open(target + ".tmp", "w", encoding="ascii", newline="\n") as fh:
        fh.writelines(p + "\n" for p in found)
    os.replace(target + ".tmp", target)
    return target, len(found)


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--cache", default=os.path.join("build", "gw2api"))
    parser.add_argument("--offline", action="store_true", help="use cached responses only")
    args = parser.parse_args(argv)
    target, count = build(args.cache, offline=args.offline)
    print(f"{count} phrases in {target}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
