#!/usr/bin/env python3
"""Preflight one private synctest actor capture; no gameplay verdict or scoring."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import subprocess
import sys

from coverage_runner import Invalid, load_matrix, load_run
from pack_run import observations


MAX_PROBE_PACKETS = 50000
MAX_VIDEO_GAP = 1.0
MIN_VIDEO_FPS = 4.0
MAX_AV_PAD = 0.5


def probe(path, *options):
    # No playlists/network protocols or separate MP4 data references.
    suffix = path.suffix.lower()
    demuxer = ["-f", {".mp4": "mov", ".webm": "matroska"}[suffix]]
    if suffix == ".mp4":
        demuxer += ["-enable_drefs", "0"]
    result = subprocess.run(
        ["ffprobe", "-v", "error", "-protocol_whitelist", "file", *demuxer,
         *options, "-of", "json", "-i", str(path)],
        text=True, capture_output=True, timeout=15, check=True,
    )
    if result.stderr:
        raise ValueError("ffprobe reported a media error")
    return json.loads(result.stdout)


def seconds(value):
    try:
        n = float(value)
    except (TypeError, ValueError):
        return None
    return n if math.isfinite(n) else None


def streams(path, require_audio):
    data = probe(path, "-show_entries",
                 "format=start_time,duration:stream=index,codec_type,width,height,channels:stream_disposition=attached_pic")
    duration = seconds(data["format"].get("duration"))
    start = seconds(data["format"].get("start_time"))
    if duration is None or duration <= 0 or start is None:
        raise ValueError("capture has no finite timeline")
    media = data["streams"]
    videos = [s for s in media if s.get("codec_type") == "video"
              and s.get("width", 0) > 0 and s.get("height", 0) > 0
              and not s.get("disposition", {}).get("attached_pic")]
    if not videos:
        raise ValueError("capture has no video stream")
    if len(videos) != 1:
        raise ValueError("capture needs exactly one non-cover-art video stream")
    audio = any(s.get("codec_type") == "audio" and s.get("channels", 0) > 0 for s in media)
    if require_audio and not audio:
        raise ValueError("capture needs an audio stream")

    # Video packet timestamps work for WebM too, where stream duration and
    # nb_frames can be absent. Read only a bounded prefix of demuxed packets.
    # Sorting PTS accounts for reordered video; DTS is not a presentation clock.
    packets = probe(path, "-read_intervals", f"%+#{MAX_PROBE_PACKETS}",
                    "-select_streams", str(videos[0]["index"]),
                    "-show_entries", "packet=pts_time,duration_time,size").get("packets", [])
    frames = {}
    for pkt in packets:
        pts = seconds(pkt.get("pts_time"))
        if pts is None or int(pkt.get("size", 0)) <= 0:
            continue
        dt = seconds(pkt.get("duration_time")) or 0
        frames[pts] = max(frames.get(pts, 0), min(MAX_AV_PAD, max(0, dt)))
    pts = sorted(frames)
    if len(pts) < 2:
        raise ValueError("capture video has fewer than two timed packets")
    gaps = [b - a for a, b in zip(pts, pts[1:])]
    # A muxer may omit packet duration. Allow only a normal single-packet
    # interval after the final PTS, not arbitrary audio-led padding.
    tail = frames[pts[-1]] or min(MAX_AV_PAD, sorted(gaps)[len(gaps) // 2])
    span = pts[-1] - pts[0] + tail
    end = pts[-1] + tail - start
    if (pts[0] - start > MAX_AV_PAD or duration - end > MAX_AV_PAD
            or span < duration - MAX_AV_PAD or max(gaps) > MAX_VIDEO_GAP
            or len(pts) < duration * MIN_VIDEO_FPS):
        raise ValueError(f"capture video is sparse or truncated: {len(pts)} timed packets, "
                         f"{span:.2f}s of video vs {duration:.2f}s container")
    # Keep downstream timestamps within the validated playable interval,
    # rather than relying on an audio-extended duration.
    return min(duration, span, max(0, end)), audio


def preflight(matrix, bundle, lanes, mark, min_seconds, require_audio):
    source, cases = load_matrix(matrix)
    summary = load_run(bundle, source, cases)
    run_id = summary["run_id"]
    raw = json.loads(bundle.read_text(encoding="utf-8"))
    required = {"server_log", "client_log", "bot_log", "video"}
    if not required <= raw["artifacts"].keys():
        raise ValueError("visual review requires client, server and bot logs plus video")
    paths = {key: (bundle.parent / raw["artifacts"][key]["path"]).resolve() for key in required}
    if paths["video"].suffix.lower() not in {".mp4", ".webm"}:
        raise ValueError("capture must be MP4 or WebM")
    if not lanes or len(set(lanes)) != len(lanes) or any(not lane.isascii() or not lane.isalpha() for lane in lanes):
        raise ValueError("use a comma-separated list of distinct lane names")
    expected = Counter("sync-" + lane for lane in lanes)
    logs = {side: observations(paths[side + "_log"], run_id, side) for side in ("server", "client")}
    for side, (rows, _) in logs.items():
        if (rows[0].get("actor_count") != len(lanes) or rows[-1].get("reason") != "duration_elapsed"
                or any(row["stage"] in {"actor_dropped", "invalid_roster"} for row in rows)
                or sum(row["stage"] == "mark" and row.get("label") == mark for row in rows) != 1):
            raise ValueError(f"{side}: need a completed run with the expected actor count and one matching clip marker")
    server, server_seq = logs["server"]
    if not server_seq.intersection(logs["client"][1]):
        raise ValueError("no matched server/client samples")
    starts = [row for row in server if row["stage"] == "go_sent"]
    clip_at = next(i for i, row in enumerate(server) if row["stage"] == "mark" and row.get("label") == mark)
    if any(row["stage"] == "go_sent" for row in server[clip_at:]):
        raise ValueError("place the clip marker after all actors start")
    ids = [row.get("id") for row in starts]
    if (Counter(row.get("actor") for row in starts) != expected
            or any(type(actor_id) is not int or actor_id <= 0 for actor_id in ids)
            or len(set(ids)) != len(ids)):
        raise ValueError("server did not start the exact expected actor roster")
    duration, audio = streams(paths["video"], require_audio)
    if duration < min_seconds:
        raise ValueError(f"capture is only {duration:.2f}s; expected at least {min_seconds:g}s")
    return {"run_id": run_id, "lanes": lanes, "marker": mark, "duration_seconds": duration,
            "audio_stream": audio, "outcome": "ready_for_manual_review", "gameplay": "not_evaluated"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--matrix", type=Path, required=True)
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--lanes", required=True)
    parser.add_argument("--mark", default="clip_01")
    parser.add_argument("--min-seconds", type=float, required=True)
    parser.add_argument("--require-audio", action="store_true")
    args = parser.parse_args()
    try:
        if not math.isfinite(args.min_seconds) or args.min_seconds <= 0:
            raise ValueError("--min-seconds must be finite and positive")
        print(json.dumps(preflight(args.matrix, args.run, args.lanes.split(","), args.mark,
                                   args.min_seconds, args.require_audio), indent=2))
        return 0
    except (Invalid, OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as exc:
        print(f"Capture needs review: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
