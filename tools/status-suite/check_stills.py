#!/usr/bin/env python3
"""Check a private PNG sequence as partial evidence, never a lane verdict."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import struct
import sys

from coverage_runner import Invalid, digest, load_matrix, load_run
from pack_run import observations

FRAME_NAME = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}[.]png")
SHA = re.compile(r"[0-9a-f]{64}")
MARK = re.compile(r"[A-Za-z0-9_-]{1,40}")
PNG = b"\x89PNG\r\n\x1a\n"
IEND = b"\0\0\0\0IEND\xaeB\x60\x82"


def case_window(rows, side, label, count, started):
    marks = [i for i, row in enumerate(rows) if row["stage"] == "mark" and row.get("label") == label]
    if (rows[0].get("actor_count") != count or rows[-1].get("reason") != "duration_elapsed"
            or len(marks) != 1 or any(r["stage"] in {"actor_dropped", "invalid_roster"} for r in rows)):
        raise ValueError(f"{side}: need a completed run with expected actor count and one still marker")
    i = marks[0]
    begin, mark, end = (r.get("ms") for r in (rows[0], rows[i], rows[-1]))
    if any(type(t) is not int for t in (begin, mark, end)) or not 0 <= begin <= mark < end:
        raise ValueError(f"{side}: invalid still marker timing")
    if started is not None:
        if any(r["stage"] == "go_sent" for r in rows[i:]):
            raise ValueError("place the still marker after all actors start")
        actual = [r for r in rows[:i] if r["stage"] == "go_sent"]
        ids = [r.get("id") for r in actual]
        if (Counter(r.get("actor") for r in actual) != started
                or any(type(k) is not int or k <= 0 for k in ids) or len(set(ids)) != len(ids)):
            raise ValueError("server did not start the exact expected actor roster")
    return end - mark


def png_size(path):
    # Structural identification only. Do not decode images or claim pixel novelty.
    with path.open("rb") as file:
        head = file.read(24)
        file.seek(-12, 2)
        tail = file.read(12)
    if len(head) != 24 or head[:16] != PNG + b"\x00\x00\x00\x0dIHDR" or tail != IEND:
        raise ValueError("expected a PNG still")
    w, h = struct.unpack(">II", head[16:])
    if not 1 <= w <= 8192 or not 1 <= h <= 8192:
        raise ValueError("invalid PNG dimensions")
    return w, h


def verify_index(index, run_dir, run_id, mark, remaining_ms):
    if (index.is_symlink() or not index.resolve().is_relative_to(run_dir) or index.suffix != ".json"
            or not index.is_file() or index.stat().st_size > 64 * 1024):
        raise ValueError("still index must be a local JSON file inside the run directory")
    raw = json.loads(index.read_text(encoding="utf-8"))
    if (not isinstance(raw, dict) or set(raw) != {"schema", "run_id", "marker", "frames"}
            or type(raw["schema"]) is not int or raw["schema"] != 1
            or raw["run_id"] != run_id or raw["marker"] != mark
            or not isinstance(raw["frames"], list) or not 2 <= len(raw["frames"]) <= 60):
        raise ValueError("index needs schema 1, matching run/marker and 2–60 stills")
    paths, hashes = set(), set()
    parent = index.resolve().parent
    last, size, dimensions = -1, 0, None
    for row in raw["frames"]:
        if not isinstance(row, dict) or set(row) != {"file", "offset_ms", "sha256"}:
            raise ValueError("each still needs file, offset_ms and sha256")
        name, ms, sha = (row[k] for k in ("file", "offset_ms", "sha256"))
        if not isinstance(name, str) or not FRAME_NAME.fullmatch(name) or name in paths:
            raise ValueError("still path must be a unique PNG basename beside the index")
        if type(ms) is not int or not last < ms < remaining_ms:
            raise ValueError("still offsets must increase strictly and stay inside both logged marker windows")
        if not isinstance(sha, str) or not SHA.fullmatch(sha) or sha in hashes:
            raise ValueError("still SHA-256 must be valid and unique")
        path = parent / name
        if path.is_symlink() or not path.is_file():
            raise ValueError("still must be a regular, non-symlink file beside the index")
        length = path.stat().st_size
        size += length
        if not 45 <= length <= 24 * 1024 * 1024 or size > 256 * 1024 * 1024:
            raise ValueError("still size is invalid or sequence exceeds 256 MiB")
        current = png_size(path)
        if dimensions is not None and current != dimensions:
            raise ValueError("still geometry changed")
        if digest(path) != sha:
            raise ValueError("still SHA-256 mismatch")
        dimensions = current
        paths.add(name)
        hashes.add(sha)
        last = ms
    return raw["frames"], dimensions


def inspect(matrix, bundle, index, lanes, mark):
    if (not lanes or len(set(lanes)) != len(lanes)
            or any(not re.fullmatch(r"[a-z]+", lane) for lane in lanes) or not MARK.fullmatch(mark)):
        raise ValueError("use distinct actor lanes and a valid still marker")
    source, cases = load_matrix(matrix)
    run_id = load_run(bundle, source, cases)["run_id"]
    raw = json.loads(bundle.read_text(encoding="utf-8"))
    need = {"server_log", "client_log", "bot_log"}
    if not need <= raw["artifacts"].keys():
        raise ValueError("partial evidence requires server, client and bot logs")
    if raw["results"]:
        raise ValueError("use an unscored run bundle for stills")
    logs = {side: observations(bundle.parent / raw["artifacts"][side + "_log"]["path"], run_id, side)
            for side in ("server", "client")}
    if not logs["server"][1].intersection(logs["client"][1]):
        raise ValueError("no matched server/client samples")
    roster = Counter("sync-" + lane for lane in lanes)
    limit = min(case_window(logs["server"][0], "server", mark, len(lanes), roster),
                case_window(logs["client"][0], "client", mark, len(lanes), None))
    frames, geometry = verify_index(index, bundle.parent.resolve(), run_id, mark, limit)
    return {"outcome": "partial_visual_evidence", "run_id": run_id, "lanes": lanes, "marker": mark,
            "still_count": len(frames), "geometry": geometry,
            "submitted_offsets_ms": [row["offset_ms"] for row in frames],
            "timing": "operator_offsets_relative_to_client_mark_not_independently_verified",
            "continuous_motion": "not_evaluated", "audio": "not_evaluated",
            "gameplay": "not_evaluated", "counts_toward_score": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("matrix", "run", "index"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--lanes", required=True)
    parser.add_argument("--mark", default="still_01")
    args = parser.parse_args()
    try:
        print(json.dumps(inspect(args.matrix, args.run, args.index, args.lanes.split(","), args.mark), indent=2))
        return 0
    except (Invalid, OSError, ValueError, TypeError, KeyError) as exc:
        print(f"Cannot register stills: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
