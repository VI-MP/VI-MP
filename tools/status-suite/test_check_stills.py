import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

from check_stills import inspect
from coverage_runner import Invalid
from visual_queue import merge_reviews

MATRIX = Path(__file__).resolve().with_name("status-matrix.json")
RUN = "C2-still"


def png(value):
    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data)))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 0, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(bytes([0, value])))
            + chunk(b"IEND", b""))


class StillTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.bundle = self.root / "run.json"
        self.index = self.root / "stills" / "stills.json"
        self.index.parent.mkdir()
        self.raw = dict(schema=1, run_id=RUN, marker="still_01", frames=[])
        for n, ms in ((1, 125), (2, 950)):
            p = self.index.parent / f"frame-{n}.png"
            p.write_bytes(png(n))
            self.raw["frames"].append(dict(file=p.name, offset_ms=ms, sha256=self.digest(p)))
        self.logs = {kind: self.root / (kind + ".log") for kind in ("server", "client", "bot")}
        self.logs["bot"].write_text("sync-shoot: stimulus: shot 0\n")
        for side in ("server", "client"):
            rows = [
                dict(stage="begin", ms=0, actor_count=1),
                dict(stage="mark", ms=1200, label="still_01"),
                dict(stage="sample", ms=1700, seq=1),
                dict(stage="end", ms=2200 if side == "client" else 2500, reason="duration_elapsed"),
            ]
            if side == "server":
                rows.insert(1, dict(stage="go_sent", ms=1100, actor="sync-shoot", id=2))
            self.logs[side].write_text("".join("[synctest-evidence] " + json.dumps(
                dict(row, schema=1, run_id=RUN, side=side)) + "\n" for row in rows))
        self.manifest()

    @staticmethod
    def digest(path):
        return hashlib.sha256(path.read_bytes()).hexdigest()

    def manifest(self):
        self.bundle.write_text(json.dumps({
            "run_id": RUN, "started_at": "2026-12-19T01:30:00Z",
            "matrix_revision": json.loads(MATRIX.read_text())["source"]["revision"],
            "target": {"client": "client-build", "bot": "bot-build", "server": "server-build", "profile": "private"},
            "artifacts": {side+"_log": dict(path=p.name, sha256=self.digest(p)) for side, p in self.logs.items()},
            "results": [],
        }))

    def check(self):
        self.index.write_text(json.dumps(self.raw))
        return inspect(MATRIX, self.bundle, self.index, ["shoot"], "still_01")

    def test_cli_accepts_discrete_partial_evidence_only(self):
        self.index.write_text(json.dumps(self.raw))
        result = subprocess.run([
            sys.executable, str(MATRIX.with_name("check_stills.py")), "--matrix", str(MATRIX),
            "--run", str(self.bundle), "--index", str(self.index), "--lanes", "shoot",
        ], check=True, capture_output=True, text=True)
        row = json.loads(result.stdout)
        self.assertEqual(row["outcome"], "partial_visual_evidence")
        self.assertEqual(row["submitted_offsets_ms"], [125, 950])
        for key in ("gameplay", "audio", "continuous_motion"):
            self.assertEqual(row[key], "not_evaluated")
        self.assertFalse(row["counts_toward_score"])
        self.assertNotIn("verdict", row)
        plan = {"shoot": {"roster": ["shoot"], "budget_seconds": 10, "require_audio": True, "status": "pending"}}
        approved = dict(lane="shoot", verdict="pass", observation="claimed pass", bundle="run.json",
                        cue_seconds=[0.5], marker="still_01")
        with self.assertRaisesRegex(ValueError, "requires client, server and bot logs plus video"):
            merge_reviews(plan, [approved], self.root.resolve(), MATRIX)
        self.assertEqual(plan["shoot"]["status"], "pending")

    def test_timestamps_must_be_strict_and_in_both_log_windows(self):
        for bad in (125, 100, 1000, 1150, True, 200.5, -1):
            with self.subTest(bad=bad):
                self.raw["frames"][1]["offset_ms"] = bad
                with self.assertRaisesRegex(ValueError, "offsets"):
                    self.check()

    def test_rejects_paths_duplicates_symlinks_and_bad_hashes(self):
        row = self.raw["frames"][1]
        original = row.copy()
        for bad in ("frame-1.png", "../frame-2.png", "/tmp/frame-2.png", "sub/frame-2.png"):
            with self.subTest(bad=bad):
                row["file"] = bad
                with self.assertRaisesRegex(ValueError, "unique PNG basename"):
                    self.check()
        row.update(original, sha256=self.raw["frames"][0]["sha256"])
        with self.assertRaisesRegex(ValueError, "valid and unique"):
            self.check()
        row.update(original, sha256="a" * 64)
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            self.check()
        row.update(original, file="link.png")
        (self.index.parent / "link.png").symlink_to("frame-2.png")
        with self.assertRaisesRegex(ValueError, "non-symlink"):
            self.check()

    def test_hashes_and_log_alignment_required(self):
        self.logs["client"].write_text(self.logs["client"].read_text().replace('"seq": 1', '"seq": 99'))
        with self.assertRaisesRegex(Invalid, "SHA-256 mismatch"):
            self.check()
        self.manifest()
        with self.assertRaisesRegex(ValueError, "no matched"):
            self.check()
