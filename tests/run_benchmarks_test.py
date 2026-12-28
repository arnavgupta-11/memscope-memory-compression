"""Tests for the arithmetic and tables in benchmarks/run_benchmarks.py."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "benchmarks"))
import run_benchmarks  # noqa: E402  (needs the path set above)


def scheme(original_bytes, encoded_bits):
    captured = original_bytes > 0
    return {
        "original_bytes": original_bytes,
        "encoded_bits": encoded_bits,
        "compression_ratio": original_bytes * 8 / encoded_bits if captured else None,
        "payload_only_ratio": None,
        "space_savings_percent": None,
        "page_ratios": {"minimum": 1, "median": 2, "percentile_95": 3} if captured else None,
        "encoding_ms": 1.5,
    }


def page_class(pages, encoded_bits):
    size = pages * 4096
    return {
        "pages": {"captured": pages, "shared_zero": 0},
        "schemes": {name: scheme(size, encoded_bits) for name in run_benchmarks.SCHEMES},
    }


REPORT = {
    "page_classes": {
        "private_anonymous": page_class(3, 3 * 4096 * 2),
        "private_file_backed": page_class(1, 4096 * 8),
        "shared": page_class(0, 0),
    }
}


class RowsTest(unittest.TestCase):
    def setUp(self):
        self.rows = run_benchmarks.rows_from_report("example", 1, REPORT)

    def find(self, name):
        return next(r for r in self.rows if r["page_class"] == name and r["scheme"] == "bdi")

    def test_total_ratio_is_weighted_by_size_not_averaged(self):
        # Three pages at 4:1 and one at 1:1. Averaging the ratios would give 2.5.
        self.assertAlmostEqual(self.find("total")["compression_ratio"], 4 / 1.75)
        self.assertEqual(self.find("total")["pages"], 4)

    def test_class_without_pages_has_no_ratio(self):
        self.assertIsNone(self.find("shared")["compression_ratio"])
        self.assertIsNone(self.find("shared")["page_ratio_median"])

    def test_every_class_and_the_total_appear_for_each_scheme(self):
        self.assertEqual(len(self.rows), 3 * 4)

    def test_table_shows_no_data_instead_of_a_ratio(self):
        table = run_benchmarks.ratio_table(self.rows, "shared")
        self.assertIn("| example | 0.0 | no data | no data | no data |", table)


class FormattingTest(unittest.TestCase):
    def test_range_is_shown_only_when_it_differs(self):
        self.assertEqual(run_benchmarks.median_and_range([1.501, 1.502, 1.503]), "1.50")
        self.assertEqual(run_benchmarks.median_and_range([1.3, 1.1, 1.2]), "1.20 (1.10–1.30)")


class GeneratedSourceTest(unittest.TestCase):
    def test_output_is_the_same_every_time(self):
        generate = run_benchmarks.generate_cpp.generate
        self.assertEqual(generate(5), generate(5))


if __name__ == "__main__":
    unittest.main()
