#!/usr/bin/env python3
"""Build a one-row-per-lane review queue, separate from published sync coverage."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
import subprocess
import sys

from check_capture import preflight
from coverage_runner import Invalid

LANE = re.compile(r"[a-z]+")
ROW = re.compile(r"^\| ([a-z]+) \| ([0-9]+)(?:–[0-9]+)? \| ([^|]+) \|$", re.MULTILINE)
AUDIO = {"shoot", "rifle", "ambulance"}


def review_plan(lane_output, runbook):
    lanes = [line.strip() for line in lane_output.splitlines() if line.strip()]
    if not lanes or len(set(lanes)) != len(lanes) or not all(LANE.fullmatch(lane) for lane in lanes):
        raise ValueError("expected unique lane names from vimp-bot --list-lanes")
    table = ROW.findall(runbook)
    if [row[0] for row in table] != lanes:
        raise ValueError("runbook and bot lane list do not match in canonical order")
    return {lane: {"lane": lane, "budget_seconds": int(seconds), "witness": cue.strip(),
                   "require_audio": lane in AUDIO,
                   "roster": ["shoot", "melee"] if lane == "melee" else [lane],
                   "status": "pending"} for lane, seconds, cue in table}


def merge_reviews(plan, records, root, matrix, validate=preflight):
    """Only promote an explicit human judgment backed by a validated capture bundle."""
    if not isinstance(records, list):
        raise ValueError("reviews must be a list")
    seen = set()
    for record in records:
        if not isinstance(record, dict):
            raise ValueError("expected a review object")
        lane, verdict = record.get("lane"), record.get("verdict")
        if not isinstance(lane, str) or lane not in plan or lane in seen:
            raise ValueError("unknown or duplicate lane review")
        seen.add(lane)
        if verdict not in ("pass", "fail", "inconclusive"):
            raise ValueError("review must be pass, fail or inconclusive")
        observation = record.get("observation")
        if not isinstance(observation, str) or not observation.strip() or len(observation) > 1000:
            raise ValueError("provide a concise manual observation")
        row = plan[lane]
        if verdict == "inconclusive":
            row.update(status=verdict, observation=observation.strip())
            continue
        bundle_path = record.get("bundle")
        if not isinstance(bundle_path, str) or not bundle_path or Path(bundle_path).is_absolute():
            raise ValueError("bundle must be a relative run.json path")
        bundle = (root / bundle_path).resolve()
        if not bundle.is_relative_to(root) or bundle.name != "run.json":
            raise ValueError("run.json must be inside the review directory")
        timestamps = record.get("cue_seconds")
        if (not isinstance(timestamps, list) or not timestamps
                or any(type(t) not in {int, float} or not 0 <= t <= 86400 for t in timestamps)):
            raise ValueError("record one or more finite, non-negative cue timestamps")
        mark = record.get("marker")
        if not isinstance(mark, str) or not re.fullmatch(r"[A-Za-z0-9_-]{1,40}", mark):
            raise ValueError("record the clip marker used in this run")
        evidence = validate(matrix, bundle, row["roster"], mark, row["budget_seconds"], row["require_audio"])
        if evidence["outcome"] != "ready_for_manual_review" or max(timestamps) >= evidence["duration_seconds"]:
            raise ValueError("cue is outside the reviewed clip")
        row.update(status=verdict, observation=observation.strip(), run_id=evidence["run_id"],
                   cue_seconds=timestamps, marker=mark)


def summary(plan):
    tally = Counter(row["status"] for row in plan.values())
    total = len(plan)
    return {"kind": "manual_actor_lanes_not_published_sync_coverage", "total": total,
            "pass": tally["pass"], "fail": tally["fail"], "inconclusive": tally["inconclusive"],
            "pending": tally["pending"], "visual_pass_percent": round(100 * tally["pass"] / total, 2),
            "lanes": list(plan.values())}


def main():
    here = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lane-list", type=Path, required=True, help="Text from the chosen bot binary's --list-lanes")
    parser.add_argument("--runbook", type=Path, default=here.parents[1] / "docs/SYNCTEST-VISUAL-RUNBOOK.md")
    parser.add_argument("--matrix", type=Path, default=here / "status-matrix.json")
    parser.add_argument("--reviews", type=Path, help="Optional explicit review array; bundles must live below this file")
    args = parser.parse_args()
    try:
        plan = review_plan(args.lane_list.read_text(encoding="utf-8"), args.runbook.read_text(encoding="utf-8"))
        if args.reviews:
            ledger = args.reviews.resolve()
            merge_reviews(plan, json.loads(ledger.read_text(encoding="utf-8")), ledger.parent, args.matrix)
        print(json.dumps(summary(plan), ensure_ascii=False, indent=2))
        return 0
    except (Invalid, OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as exc:
        print(f"Cannot build visual queue: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
