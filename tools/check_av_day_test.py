#!/usr/bin/env python3
"""Offline qualification of the day-runner's measurement and pass/fail rules."""

import tempfile
import unittest
from pathlib import Path

from check_av_day import (atomic_json, disk_bytes, fit, markers, numbers,
                          pair_markers, period, sample_targets, summarise)


class DayRunnerTests(unittest.TestCase):
    def setUp(self):
        self.config = dict(hours=.5, every=5, window=30)
        self.rows = [dict(segment=1, elapsed_s=t + 15, segment_s=t + 15,
                          window_s=30, offset_ms=1 + t / 3600,
                          min_ms=0.5, max_ms=2, valid=1)
                     for t in sample_targets(1800, 5, 30)]

    def test_fit_units(self):
        self.assertAlmostEqual(fit([0, .5, 1], [2, 3, 4]), 2)
        self.assertIsNone(fit([1], [3]))
        self.assertIsNone(fit([1, 1], [3, 3]))

    def test_period_retains_missing_marker_number(self):
        self.assertAlmostEqual(period([50, 51.00002, 53.00006, 54.00008]), 1.00002)
        self.assertIsNone(period([0, 1]))

    def test_trace_and_signed_offsets(self):
        flashes, beeps = markers("P 100 255\nS 200 1024\nF 1000000000\n"
                                 "B 1002000000\nF 2000000000\nB 1997000000\n")
        offsets = pair_markers(flashes, beeps)
        self.assertAlmostEqual(offsets[0], 2)
        self.assertAlmostEqual(offsets[1], -3)

    def test_pairing_does_not_reuse_burst_or_shift_after_dropout(self):
        offsets = pair_markers([1, 2, 3, 4], [1.001, 3.001, 4.001])
        self.assertEqual(len(offsets), 3)
        self.assertTrue(all(abs(v - 1) < 1e-8 for v in offsets))
        single = pair_markers([1, 1.01], [1.005])
        self.assertEqual(len(single), 1)
        self.assertAlmostEqual(single[0], 5)
        self.assertEqual(pair_markers([1], [1.6]), [])

    def test_schedule_has_start_and_endpoint_without_overlap(self):
        self.assertEqual(sample_targets(1800, 5, 30), [0, 300, 600, 900, 1200, 1500, 1770])
        day = sample_targets(86400, 30, 60)
        self.assertEqual(len(day), 49)
        self.assertEqual(day[-1], 86340)
        short = sample_targets(23, 30, 10)
        self.assertEqual(short, [0, 13])
        for duration in range(62, 500):
            targets = sample_targets(duration, 1, 30)
            self.assertEqual(targets[0], 0)
            self.assertEqual(targets[-1], duration - 30)
            self.assertTrue(all(b - a >= 30 for a, b in zip(targets, targets[1:])))

    def test_full_clean_run_can_pass(self):
        result = summarise(self.rows, self.config, completed=True)
        self.assertEqual(result["verdict"], "PASS")
        self.assertAlmostEqual(result["drift_ms_per_hour"], 1)
        self.assertEqual(result["max_excursion_ms"], 1.5)

    def test_incomplete_and_empty_never_pass(self):
        self.assertEqual(summarise(self.rows, self.config)["verdict"], "RUNNING")
        self.assertEqual(summarise([], self.config, completed=True)["verdict"], "FAIL")
        self.assertEqual(summarise(self.rows[:-1], self.config, completed=True)["verdict"], "FAIL")
        self.assertEqual(summarise(self.rows, self.config, True, "interrupted")["verdict"], "FAIL")

    def test_missing_middle_window_and_late_window_fail(self):
        del self.rows[3]
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "FAIL")
        self.setUp()
        self.rows[3]["elapsed_s"] += 20
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "FAIL")

    def test_single_pairs_are_reported_not_judged(self):
        # One pair a frame and a buffer out (as on the 2026-12-22 day run) is
        # the instrument's resolution, not a slip.
        self.rows[3].update(min_ms=-30, max_ms=16.7)
        result = summarise(self.rows, self.config, True)
        self.assertEqual(result["verdict"], "PASS")
        self.assertEqual(result["max_abs_offset_ms"], 30)
        self.assertAlmostEqual(result["max_excursion_ms"], 46.7)

    def test_a_window_a_frame_off_fails(self):
        self.rows[3]["offset_ms"] = 1 + 18.0
        result = summarise(self.rows, self.config, True)
        self.assertFalse(result["windows_steady"])
        self.assertEqual(result["verdict"], "FAIL")
        self.setUp()
        self.rows[3]["offset_ms"] = 1 - 16.0   # inside one frame of the median
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "PASS")

    def test_frame_length_comes_from_the_config(self):
        self.rows[3]["offset_ms"] = 1 + 20.0
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "FAIL")
        self.config["frame_ms"] = 1000 / 30
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "PASS")

    def test_a_steady_offset_outside_r37_fails(self):
        for row in self.rows:
            row.update(offset_ms=-45, min_ms=-46, max_ms=-44)   # sound 45 ms early
        result = summarise(self.rows, self.config, True)
        self.assertTrue(result["windows_steady"])
        self.assertFalse(result["windows_in_r37"])
        self.assertEqual(result["verdict"], "FAIL")
        for row in self.rows:
            row.update(offset_ms=55, min_ms=54, max_ms=56)      # 55 ms late is inside
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "PASS")

    def test_drift_over_the_run_is_judged(self):
        for row in self.rows:
            row["offset_ms"] = float(row["elapsed_s"]) / 3600 * 12   # 6 ms over half an hour
        result = summarise(self.rows, self.config, True)
        self.assertTrue(result["windows_steady"])
        self.assertFalse(result["drift_ok"])
        self.assertEqual(result["verdict"], "FAIL")

    def test_invalid_window_is_not_dropped_to_obtain_pass(self):
        self.rows[3]["valid"] = 0
        self.assertEqual(summarise(self.rows, self.config, True)["verdict"], "FAIL")

    def test_resumed_segments_are_not_continuous_evidence(self):
        self.rows[-1]["segment"] = 2
        result = summarise(self.rows, self.config, True)
        self.assertFalse(result["continuous"])
        self.assertEqual(result["verdict"], "FAIL")
        self.assertIn("2", result["segment_drift_ms_per_hour"])

    def test_csv_strings_are_accepted(self):
        rows = [{k: str(v) for k, v in row.items()} for row in self.rows]
        self.assertEqual(summarise(rows, self.config, True)["verdict"], "PASS")

    def test_status_numbers_and_evidence_write(self):
        self.assertEqual(numbers("OK SCOPES: median=-2.3 calibration=+0.0 source=self-check"),
                         dict(median=-2.3, calibration=0))
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "summary.json"
            atomic_json(path, {"verdict": "RUNNING"})
            atomic_json(path, {"verdict": "FAIL"})
            self.assertIn("FAIL", path.read_text())
            self.assertFalse(path.with_suffix(".tmp").exists())
            self.assertEqual(disk_bytes(Path(folder)), path.stat().st_size)


if __name__ == "__main__":
    unittest.main()
