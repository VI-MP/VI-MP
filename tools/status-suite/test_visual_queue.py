import tempfile
import unittest
from pathlib import Path

from visual_queue import merge_reviews, review_plan, summary


class VisualQueue(unittest.TestCase):
    def setUp(self):
        self.plan = review_plan("shoot\nmelee\n", "| shoot | 15–20 | Shot cues. |\n| melee | 20 | Two actors. |")
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()

    def test_empty_ledger_does_not_turn_preflight_into_pass(self):
        report = summary(self.plan)
        self.assertEqual((report["total"], report["pending"], report["pass"]), (2, 2, 0))

    def test_drift_or_duplicates_stop_review(self):
        with self.assertRaises(ValueError):
            review_plan("melee\nshoot", "| shoot | 15 | Cue. |\n| melee | 20 | Cue. |")
        with self.assertRaises(ValueError):
            review_plan("shoot\nshoot", "")

    def test_pass_requires_manual_observation_and_valid_capture(self):
        record = {"lane": "shoot", "verdict": "pass", "observation": "Three groups seen and heard.",
                  "bundle": "local/run.json", "marker": "clip_01", "cue_seconds": [2, 7, 12]}

        def probe(matrix, bundle, roster, mark, minimum, audio):
            self.assertEqual((roster, mark, minimum, audio), (["shoot"], "clip_01", 15, True))
            self.assertEqual(bundle, self.root / "local/run.json")
            return {"run_id": "local", "outcome": "ready_for_manual_review", "duration_seconds": 16}

        merge_reviews(self.plan, [record], self.root, Path("matrix"), validate=probe)
        self.assertEqual(summary(self.plan)["visual_pass_percent"], 50)
        for change in ({"cue_seconds": [16]}, {"bundle": "../run.json"}, {"observation": " "}, {"verdict": []}):
            with self.subTest(change=change), self.assertRaises((ValueError, TypeError)):
                merge_reviews(self.plan, [{**record, **change}], self.root, Path("matrix"), validate=probe)

    def test_inconclusive_needs_no_clip_and_keeps_zero_passes(self):
        merge_reviews(self.plan, [{"lane": "melee", "verdict": "inconclusive", "observation": "Missing view."}],
                      self.root, Path("matrix"), validate=lambda *_: self.fail("must not probe media"))
        report = summary(self.plan)
        self.assertEqual((report["inconclusive"], report["pending"], report["pass"]), (1, 1, 0))
