"""An example add-on for Castlemist: the chunks of a pack file as a table.

Castlemist starts this with one argument, the path of request.json. What is left in the
answer folder is shown. Needs nothing but Python's standard library.
"""
import csv
import json
import os
import struct
import sys


def chunks(data):
    """Name, version, size and place of each chunk. A pack file starts with "PF"; the number at
    byte 6 says where its first chunk is. A chunk is a name, its size and then its data."""
    at = struct.unpack_from("<H", data, 6)[0]
    while at + 8 <= len(data):
        name, size = struct.unpack_from("<4sI", data, at)
        version = struct.unpack_from("<H", data, at + 8)[0] if at + 10 <= len(data) else 0
        yield name.decode("latin-1"), version, size, at
        at += 8 + size


def main():
    with open(sys.argv[1], encoding="utf-8") as f:
        request = json.load(f)
    with open(request["file"], "rb") as f:
        data = f.read()
    if len(data) < 12 or data[:2] != b"PF":
        sys.exit("This is no pack file.")
    with open(os.path.join(request["answer"], "chunks.csv"), "w", newline="", encoding="utf-8") as f:
        table = csv.writer(f)
        table.writerow(["Number", "Chunk", "Version", "Size in bytes", "Starts at"])
        for i, (name, version, size, at) in enumerate(chunks(data), 1):
            table.writerow([i, name, version, size, at])


main()
