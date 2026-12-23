"""Both CLI views of a PF32 v31 scene, with qwords beyond JSON double precision."""

import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import test_gw2dat_ids as fixture


def cinematic():
    data = bytearray(260)
    data[:16] = b"PF\x0a\0\0\0\x0c\0CINPCSCN"
    struct.pack_into("<IHH", data, 16, len(data) - 20, 31, 16)
    # Sequence, group, property, track, event, filename. Pointers are self-relative.
    for field, target in [(36, 84), (128, 136), (148, 165), (156, 178), (202, 211)]:
        struct.pack_into("<II", data, field, 1, target - field - 4)
    data[164] = 12
    struct.pack_into("<QIB", data, 165, 2**64 - 1, 251 - 173, 5)
    data[210] = 39
    struct.pack_into("<f4BQQ4f", data, 211, -1.5, 1, 2, 3, 4, 2**63 + 3, 9, 1, 2, 3, 4)
    struct.pack_into("<HH", data, 251, 7001 + 255, 256)
    return data


def check(cli, dat):
    fixture.ROW_PAYLOADS[2] = cinematic()
    fixture.build_dat(dat)
    cmd = [cli, "cinematic-tracks", "--dat", str(dat), "--file-id", "7004"]
    default = json.loads(subprocess.check_output(cmd))
    full = json.loads(subprocess.check_output(cmd + ["--details"]))
    group = full["sequence"][0]["trackGroup"][0]
    assert group.pop("flags") == 0
    assert group.pop("prop") == [{"type": 5, "value": str(2**64 - 1), "fileId": 7001}]
    track = group["track"][0]
    assert track.pop("channel") == "load text" and track.pop("confidence") == "strong"
    event, = track.pop("triggerKey")
    assert event.pop("valueBits") == list(struct.unpack("<4I", struct.pack("<4f", 1, 2, 3, 4)))
    assert event == dict(time=-1.5, flags=[1, 2, 3, 4], token1=str(2**63 + 3),
                         token2="9", value=[1, 2, 3, 4])
    assert default == full


if __name__ == "__main__":
    Path(sys.argv[2]).mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=sys.argv[2]) as root:
        check(sys.argv[1], Path(root) / "cinematic.dat")
