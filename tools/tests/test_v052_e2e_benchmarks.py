from __future__ import annotations

import math
import unittest

from tools import run_v052_e2e_benchmarks as e2e


class V052E2EBenchmarkTests(unittest.TestCase):
    def test_canonical_cases_cover_ten_in_memory_suites(self) -> None:
        self.assertEqual(len(e2e.CANONICAL_CASES), 10)
        self.assertEqual(e2e.CANONICAL_CASES[0], "bench_01_rolling_suite_2520d")
        self.assertIn("bench_07b_risk_parity_20a", e2e.CANONICAL_CASES)
        self.assertEqual(e2e.CANONICAL_CASES[-1], "bench_09_factor_analyze_by_group_50k")

    def test_max_abs_diff_enforces_shape_and_nan_masks(self) -> None:
        self.assertAlmostEqual(
            e2e.max_abs_diff([1.0, math.nan, -2.0], [1.0, math.nan, -2.0]),
            0.0,
        )
        with self.assertRaises(AssertionError):
            e2e.max_abs_diff([1.0, math.nan], [1.0, 0.0])
        with self.assertRaises(AssertionError):
            e2e.max_abs_diff([1.0, 2.0], [1.0])

    def test_run_abba_series_computes_speedup_and_bootstrap_ci(self) -> None:
        calls: list[str] = []

        def ref_fn() -> float:
            calls.append("A")
            return 10.0

        def cand_fn() -> float:
            calls.append("B")
            return 2.0

        summary = e2e.run_abba_series(ref_fn, cand_fn, pairs=10)
        # 2 warmup pairs (4 calls) + 10 measured pairs (20 calls) = 24 calls
        self.assertEqual(len(calls), 24)
        self.assertEqual(calls[:4], ["A", "B", "B", "A"])
        self.assertAlmostEqual(summary["speedup_reference_over_candidate"], 5.0)
        self.assertIsNotNone(summary["bootstrap_regression"])
        self.assertEqual(summary["bootstrap_regression"]["status"], "PASS")
        self.assertEqual(summary["bootstrap_regression"]["seed"], 92_026)
        self.assertEqual(summary["bootstrap_regression"]["resamples"], 10_000)


if __name__ == "__main__":
    unittest.main()
