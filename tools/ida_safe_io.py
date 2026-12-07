"""File safety for the IDA export scripts (C2 item 3: T02-F05, T02-F11). No IDA imports, so
tests/tools/test_ida_safe_io.py runs it with plain Python.

write_json_atomic: the JSON goes to a temporary file beside the target, created exclusively under a
unique name, written, flushed to disk and closed, then os.replace()d over the target. A reader sees the
old file or the new one; a failure (or an interrupted run) leaves the old one and removes the
temporary file.

load_checkpoint: a resume checkpoint is used only when it was written for the same input, IDB and
export settings (its "identity") and has the expected shape; anything else is refused with a reason,
so a stale checkpoint from another database or scope is never merged into this export.
"""
import json
import os
import tempfile


def write_json_atomic(path, obj, **dump_kwargs):
    """json.dump(obj, ..., **dump_kwargs) to `path`, replacing it all at once (see the module doc)."""
    folder = os.path.dirname(os.path.abspath(path))
    fd, tmp = tempfile.mkstemp(prefix=os.path.basename(path) + ".", suffix=".tmp", dir=folder)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as fh:   # text mode, as the scripts always wrote
            json.dump(obj, fh, **dump_kwargs)
            fh.flush()
            os.fsync(fh.fileno())
        os.replace(tmp, path)
    except BaseException:
        try:
            os.remove(tmp)
        except OSError:
            pass
        raise


# What a checkpoint holds besides its identity, and the type of each.
CHECKPOINT_FIELDS = {
    "functions": list,
    "data": list,
    "labels": list,
    "comments": list,
    "resume": int,
}


def load_checkpoint(part, identity):
    """(state, None) for a usable checkpoint at `part`; (None, why) when there is none or it cannot be
    used (unreadable, the wrong shape, or written for another input / IDB / scope / settings)."""
    if not os.path.exists(part):
        return None, None
    try:
        with open(part, encoding="utf-8") as fh:
            state = json.load(fh)
    except (OSError, ValueError) as exc:
        return None, "checkpoint %s is unreadable (%s)" % (part, exc)
    if not isinstance(state, dict):
        return None, "checkpoint %s is not a JSON object" % part
    for key, kind in CHECKPOINT_FIELDS.items():
        value = state.get(key)
        if not isinstance(value, kind) or (kind is int and isinstance(value, bool)):
            return None, "checkpoint %s has no valid %r" % (part, key)
    theirs = state.get("identity")
    if not isinstance(theirs, dict):
        return None, "checkpoint %s predates identity checks; starting over" % part
    if theirs != identity:
        diff = sorted(k for k in set(theirs) | set(identity) if theirs.get(k) != identity.get(k))
        return None, "checkpoint %s is for another export (%s differ); starting over" % (part, ", ".join(diff))
    return state, None
