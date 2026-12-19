import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from check_capture import preflight, streams
from coverage_runner import Invalid

MATRIX = Path(__file__).resolve().with_name("status-matrix.json")
RUN = "C2-capture"


class CaptureTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.bundle = self.root / "run.json"
        self.video = self.root / "capture.mp4"
        self.video.write_bytes(b"not a real clip")
        self.server = self.root / "server.log"
        self.client = self.root / "client.log"
        self.bot = self.root / "bot.log"
        self.bot.write_text("sync-shoot: stimulus: shot 0\n")
        for side, path in [("server", self.server), ("client", self.client)]:
            rows = [
                dict(stage="begin", actor_count=1),
                dict(stage="mark", label="clip_01"),
                dict(stage="sample", seq=1),
                dict(stage="end", reason="duration_elapsed"),
            ]
            if side == "server":
                rows.insert(1, dict(stage="go_sent", actor="sync-shoot", id=2))
            path.write_text("".join("[synctest-evidence] " + json.dumps(
                dict(row, schema=1, run_id=RUN, side=side)) + "\n" for row in rows))
        self.manifest()

    def manifest(self):
        self.bundle.write_text(json.dumps({
            "run_id": RUN, "started_at": "2026-12-19T01:30:00Z",
            "matrix_revision": json.loads(MATRIX.read_text())["source"]["revision"],
            "target": {"client": "client-build", "bot": "bot-build", "server": "server-build", "profile": "private"},
            "artifacts": {kind: {"path": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
                          for kind, path in {"server_log": self.server, "client_log": self.client,
                                             "bot_log": self.bot, "video": self.video}.items()},
            "results": [],
        }))

    def check(self, lanes=None, mark="clip_01", minimum=10):
        return preflight(MATRIX, self.bundle, lanes or ["shoot"], mark, minimum, True)

    @patch("check_capture.streams", return_value=(12, True))
    def test_valid_no_verdict(self, probe):
        result = self.check()
        self.assertEqual(result["gameplay"], "not_evaluated")
        self.assertEqual(result["outcome"], "ready_for_manual_review")
        self.assertNotIn("results", result)
        probe.assert_called_once_with(self.video.resolve(), True)

    @patch("check_capture.streams", return_value=(9, True))
    def test_short_video(self, _):
        with self.assertRaisesRegex(ValueError, "only 9.00"):
            self.check()

    @patch("check_capture.streams")
    def test_mismatched_roster_marker_or_digest_never_run_probe(self, probe):
        with self.assertRaisesRegex(ValueError, "expected actor roster"):
            self.check(["turn"])
        with self.assertRaisesRegex(ValueError, "clip marker"):
            self.check(mark="unrelated")
        self.video.write_bytes(b"tampered")
        with self.assertRaisesRegex(Invalid, "SHA-256"):
            self.check()
        probe.assert_not_called()

    @patch("check_capture.subprocess.run")
    def test_media_requires_audio_when_requested_and_real_video(self, run):
        def reply(media):
            run.side_effect = [
                subprocess.CompletedProcess([], 0, json.dumps(
                    {"format": {"duration": "12.0", "start_time": "0.0"}, "streams": media}), ""),
                subprocess.CompletedProcess([], 0, json.dumps(
                    {"packets": [{"pts_time": i/10, "duration_time": 0.1, "size": 100}
                                 for i in range(120)]}), ""),
            ]
        video = {"index": 0, "codec_type": "video", "width": 16, "height": 16}
        reply([video])
        with self.assertRaisesRegex(ValueError, "audio stream"):
            streams(self.video, True)
        reply([video])
        self.assertAlmostEqual(streams(self.video, False)[0], 12.0)
        reply([dict(video, disposition={"attached_pic": 1})])
        with self.assertRaisesRegex(ValueError, "video stream"):
            streams(self.video, False)

    @unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("ffprobe"), "needs ffmpeg and ffprobe")
    def test_cli_rejects_audio_longer_than_truncated_video_in_mp4_and_webm(self):
        for suffix, vcodec, acodec in (
                (".mp4", "mpeg4", "aac"), (".webm", "libvpx-vp9", "libopus")):
            self.video = self.root / ("capture" + suffix)
            for video_seconds, accepted in ((0.3, False), (2.2, True)):
                with self.subTest(suffix=suffix, accepted=accepted):
                    subprocess.run([
                        "ffmpeg", "-y", "-v", "error", "-f", "lavfi", "-i",
                        f"testsrc2=size=64x64:rate=12:duration={video_seconds}",
                        "-f", "lavfi", "-i", "sine=frequency=440:duration=2.2",
                        "-c:v", vcodec, "-c:a", acodec, str(self.video),
                    ], capture_output=True, check=True, timeout=20)
                    self.manifest()
                    result = subprocess.run([
                        sys.executable, str(MATRIX.with_name("check_capture.py")), "--matrix",
                        str(MATRIX), "--run", str(self.bundle), "--lanes", "shoot",
                        "--min-seconds", "2", "--require-audio",
                    ], text=True, capture_output=True, timeout=40)
                    self.assertEqual(result.returncode, 0 if accepted else 2, result.stderr)
                    if accepted:
                        self.assertEqual(json.loads(result.stdout)["gameplay"], "not_evaluated")
                    else:
                        self.assertIn("video is sparse or truncated", result.stderr)
