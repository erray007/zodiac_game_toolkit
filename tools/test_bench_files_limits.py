"""Tests for tools/bench_files_limits.py, the pack read gate's limit rule: the highest median ratio times 1.25, rounded up to 0.1, in exact
decimal arithmetic (Task 13 follow-up: the first limits were rounded by hand in binary floating point)."""

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from decimal import Decimal
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import bench_files_limits


def write_job(folder: Path, os_name: str, cpu: str, ratios: list) -> None:
    """A gate folder with one files-<n>.json per process; ratios holds each process's (sequential, random seek)."""
    folder.mkdir(parents=True)
    for index, (sequential, seek) in enumerate(ratios, start=1):
        lines = [json.dumps({"machine": {"cpu": cpu, "logical_cores": 4, "os": os_name}})]
        # The ratios as bench_files writes them: decimal text, not a binary float's repr.
        lines.append('{"op":"pack_read_sequential","new_ns":1.0,"addon_ns":1.0,"ratio":%s}' % sequential)
        lines.append('{"op":"pack_read_random_seek","new_ns":1.0,"addon_ns":1.0,"ratio":%s}' % seek)
        (folder / f"files-{index}.json").write_text("\n".join(lines) + "\n", encoding="utf-8")


class LimitTests(unittest.TestCase):
    def test_the_rule_is_exact(self):
        # 36.640 * 1.25 is exactly 45.8: no rounding up past it (binary floating point gives 45.800000000000004 and a ceil of 45.9).
        self.assertEqual(bench_files_limits.limit("36.640"), Decimal("45.8"))
        self.assertEqual(bench_files_limits.limit("36.6402"), Decimal("45.9"))
        self.assertEqual(bench_files_limits.limit("8.0"), Decimal("10.0"))
        self.assertEqual(bench_files_limits.limit("8.7532"), Decimal("11.0"))
        self.assertEqual(bench_files_limits.limit("7.1314"), Decimal("9.0"))
        self.assertEqual(bench_files_limits.limit("12.329"), Decimal("15.5"))

    def test_the_highest_job_median_per_system_and_operation(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            write_job(root / "w1", "Windows 10.0.26100", "EPYC 7763", [("8.5", "6.1"), ("8.7", "6.2"), ("8.6", "9.9")])
            write_job(root / "w2", "Windows 10.0.26100", "Xeon 8573C", [("5.9", "7.1"), ("5.8", "7.0"), ("6.0", "7.2")])
            write_job(root / "l1", "Linux 6.8.0", "Xeon 8573C", [("10.0", "36.640"), ("10.1", "36.640"), ("9.9", "30.0")])
            out = io.StringIO()
            with redirect_stdout(out):
                code = bench_files_limits.main([str(root / "w1"), str(root / "w2"), str(root / "l1")])
        self.assertEqual(code, 0)
        text = out.getvalue()
        # Windows: sequential medians 8.6 and 5.9 -> 10.75 -> 10.8; random seek medians 6.2 and 7.1 -> 8.875 -> 8.9 (the 9.9 of one
        # process is no median).
        self.assertIn("Windows pack_read_sequential: 2 jobs, medians 5.9-8.6 (highest on EPYC 7763), limit 10.8", text)
        self.assertIn("Windows pack_read_random_seek: 2 jobs, medians 6.2-7.1 (highest on Xeon 8573C), limit 8.9", text)
        self.assertIn("Linux pack_read_random_seek: 1 jobs, medians 36.640-36.640 (highest on Xeon 8573C), limit 45.8", text)

    def test_a_folder_without_results_fails(self):
        with tempfile.TemporaryDirectory() as temp:
            with redirect_stdout(io.StringIO()):
                self.assertEqual(bench_files_limits.main([temp]), 2)


if __name__ == "__main__":
    unittest.main()
