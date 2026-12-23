"""Fetch (endpoint, id, name) rows from the public, keyless GW2 API v2 for the object-name search.

Usage: python -I tools/object_names/fetch_api_names.py --cache <dir> [--offline]

Writes <cache>/raw/*.json (the responses, reused on later runs) and <cache>/api-names.tsv:
endpoint <TAB> id <TAB> English name, sorted. recover.py matches a name to the content object
whose data id is that id (docs/research/gw2-content-objects.md).

Small endpoints are read with ids=all. Items, skins, achievements and skills are read 200 ids
a request. About 600 requests, a quarter second apart. No API key, no account data and a
generic User-Agent. The fetched data stays out of the repository.
"""
import argparse
import json
import os
import re
import sys
import time
import urllib.request

API = "https://api.guildwars2.com/v2/"
USER_AGENT = "Mozilla/5.0 (compatible; gw2-api-client)"
WHOLE = ("maps", "stories", "stories/seasons", "achievements/categories", "achievements/groups",
         "professions", "specializations", "races", "pets", "legends", "mounts/types",
         "mounts/skins", "dungeons", "raids", "masteries", "currencies", "titles", "gliders",
         "outfits", "minis", "finishers", "mailcarriers", "novelties", "emotes", "jadebots",
         "skiffs", "wvw/objectives", "wvw/abilities", "wvw/upgrades", "pvp/heroes", "pvp/ranks",
         "worlds", "guild/upgrades", "backstory/questions", "backstory/answers", "quests", "traits",
         "itemstats", "colors", "materials", "home/nodes", "home/cats", "continents", "pvp/amulets",
         "homestead/decorations", "homestead/decorations/categories", "homestead/glyphs",
         "wizardsvault/objectives")
PAGED = ("items", "skins", "achievements", "skills")
PAUSE_SECONDS = 0.25
PAGE = 200


def http_get(path):
    request = urllib.request.Request(API + path, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(request, timeout=90) as response:
        return response.read()


def cached(cache, key, path, offline):
    raw = os.path.join(cache, "raw", re.sub(r"[^A-Za-z0-9]+", "_", key) + ".json")
    if not os.path.exists(raw):
        if offline:
            raise FileNotFoundError(raw + " is not cached and --offline was given")
        try:
            data = http_get(path)
            json.loads(data)
        except Exception as error:  # an endpoint that is gone or empty gives no rows
            print(f"skipped {path[:60]}: {error}", file=sys.stderr)
            data = b"[]"
        os.makedirs(os.path.dirname(raw), exist_ok=True)
        with open(raw, "wb") as fh:
            fh.write(data)
        time.sleep(PAUSE_SECONDS)
    with open(raw, "rb") as fh:
        return json.loads(fh.read())


def rows_of(endpoint, data):
    for entry in data if isinstance(data, list) else ():
        if isinstance(entry, dict) and isinstance(entry.get("name"), str) and entry["name"].strip():
            yield endpoint, str(entry.get("id", "")), " ".join(entry["name"].split())


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", required=True)
    ap.add_argument("--offline", action="store_true")
    args = ap.parse_args(argv)
    rows = set()
    for endpoint in WHOLE:
        rows.update(rows_of(endpoint, cached(args.cache, endpoint, endpoint + "?ids=all&lang=en", args.offline)))
    for endpoint in PAGED:
        ids = cached(args.cache, endpoint + "_ids", endpoint, args.offline)
        for at in range(0, len(ids), PAGE):
            chunk = ",".join(str(i) for i in ids[at:at + PAGE])
            rows.update(rows_of(endpoint, cached(args.cache, f"{endpoint}_{at}", f"{endpoint}?ids={chunk}&lang=en", args.offline)))
    with open(os.path.join(args.cache, "api-names.tsv"), "w", encoding="utf-8", newline="\n") as fh:
        fh.writelines("\t".join(row) + "\n" for row in sorted(rows))
    print(json.dumps({"rows": len(rows)}))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
