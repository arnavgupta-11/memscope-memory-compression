#!/usr/bin/env python3
"""Runs the benchmark workloads under MemScope and summarises the results.

Writes environment.json, runs.csv and summary.md to the output folder, and MemScope's full
report of every run to its raw/ folder.
"""

import argparse
import csv
import json
import os
import pathlib
import platform
import sqlite3
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
WORKLOADS = pathlib.Path(__file__).resolve().parent / "workloads"
sys.path.insert(0, str(WORKLOADS))
import generate_cpp  # noqa: E402  (needs the path set above)

SCHEMES = ("zero_page", "bdi", "fpc")
HEADLINE_CLASS = "private_anonymous"
# Longest a workload may take to pause itself, or to be measured once paused.
TIMEOUT_SECONDS = 300
COMPILER_PAUSE_POINTS = (25, 50, 75)

FULL = {"megabytes": 64, "objects": 150_000, "numbers": 4_000_000, "orders": 300_000, "units": 12}
QUICK = {"megabytes": 8, "objects": 5_000, "numbers": 100_000, "orders": 5_000, "units": 4}


class BenchmarkError(Exception):
    """A workload or MemScope did not behave as the benchmark needs."""


class Workload:
    """A command to measure. It pauses itself unless pause_after_ms is given."""

    def __init__(self, name, command, pause_after_ms=None):
        self.name = name
        self.command = [str(part) for part in command]
        self.pause_after_ms = pause_after_ms


def self_pausing_workloads(build, sizes):
    synthetic = ("zeros", "small-integers", "pointers", "repeated-values", "random")
    python = [sys.executable, WORKLOADS / "python_workload.py"]
    return [
        *(
            Workload(f"synthetic-{kind}", [build / "synthetic_workload", kind, sizes["megabytes"]])
            for kind in synthetic
        ),
        Workload("python-objects", [*python, "objects", sizes["objects"]]),
        Workload("python-numbers", [*python, "numbers", sizes["numbers"]]),
        Workload("sqlite", [build / "sqlite_workload", sizes["orders"]]),
    ]


def compiler_workloads(folder, sizes):
    """Clang cannot pause itself, so it is paused at set fractions of its compile time.

    The fastest of three compiles is used, so that the last pause still comes before the end.
    """
    source = folder / "generated.cpp"
    source.write_text(generate_cpp.generate(sizes["units"]))
    command = ["clang++", "-std=c++20", "-O2", "-c", source, "-o", folder / "generated.o"]
    durations = []
    for _ in range(3):
        started = time.monotonic()
        subprocess.run(command, check=True, timeout=TIMEOUT_SECONDS)
        durations.append(time.monotonic() - started)
    duration_ms = min(durations) * 1000
    return [
        Workload(f"compiler-{percent}%", command, round(duration_ms * percent / 100))
        for percent in COMPILER_PAUSE_POINTS
    ]


def measure(memscope, workload, report_path):
    """Runs MemScope once and returns its report."""
    pauses_itself = workload.pause_after_ms is None
    pause_after = TIMEOUT_SECONDS * 1000 if pauses_itself else workload.pause_after_ms
    options = ["--pause-after", str(pause_after), "--output", str(report_path)]
    result = subprocess.run(
        [str(memscope), "run", *options, "--", *workload.command],
        capture_output=True,
        text=True,
        timeout=2 * TIMEOUT_SECONDS,
        check=False,
    )
    if result.returncode != 0:
        raise BenchmarkError(f"{workload.name}: {result.stderr.strip()}")
    report = json.loads(report_path.read_text())
    expected = "workload" if pauses_itself else "timer"
    if report["checkpoint"]["chosen_by"] != expected:
        raise BenchmarkError(f"{workload.name}: was not paused by the {expected}")
    return report


def ratio(original_bytes, bits):
    return original_bytes * 8 / bits if original_bytes and bits else None


def rows_from_report(workload_name, run, report):
    """One row per page class and scheme, plus a total over all classes for each scheme."""
    rows = []
    classes = report["page_classes"]
    for scheme in SCHEMES:
        for class_name, page_class in classes.items():
            result = page_class["schemes"][scheme]
            pages = result["page_ratios"] or {}
            rows.append(
                {
                    "workload": workload_name,
                    "run": run,
                    "page_class": class_name,
                    "scheme": scheme,
                    "pages": page_class["pages"]["captured"],
                    "shared_zero_pages": page_class["pages"]["shared_zero"],
                    "original_bytes": result["original_bytes"],
                    "encoded_bits": result["encoded_bits"],
                    "compression_ratio": result["compression_ratio"],
                    "payload_only_ratio": result["payload_only_ratio"],
                    "segmented_ratio": result.get("segmented_ratio"),
                    "space_savings_percent": result["space_savings_percent"],
                    "page_ratio_minimum": pages.get("minimum"),
                    "page_ratio_median": pages.get("median"),
                    "page_ratio_percentile_95": pages.get("percentile_95"),
                    "encoding_ms": result["encoding_ms"],
                }
            )
        parts = rows[-len(classes) :]
        original = sum(row["original_bytes"] for row in parts)
        encoded = sum(row["encoded_bits"] for row in parts)
        total = ratio(original, encoded)
        rows.append(
            {
                "workload": workload_name,
                "run": run,
                "page_class": "total",
                "scheme": scheme,
                "pages": sum(row["pages"] for row in parts),
                "original_bytes": original,
                "encoded_bits": encoded,
                "compression_ratio": total,
                "space_savings_percent": (1 - 1 / total) * 100 if total else None,
                "encoding_ms": sum(row["encoding_ms"] for row in parts),
            }
        )
    return rows


def command_output(*command):
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout


def memscope_commit():
    """The commit being measured. The variable serves copies of the source without Git data."""
    if commit := os.environ.get("MEMSCOPE_COMMIT"):
        return commit
    try:
        return command_output("git", "-C", str(ROOT), "describe", "--always", "--dirty").strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def cpu_model():
    lines = dict(line.split(":", 1) for line in command_output("lscpu").splitlines() if ":" in line)
    fields = (lines.get(name, "").strip() for name in ("Vendor ID", "Model name"))
    return " ".join(field for field in fields if field not in ("", "-")) or "unknown"


def describe_environment(report, repeats, sizes):
    huge_pages = pathlib.Path("/sys/kernel/mm/transparent_hugepage/enabled")
    release = platform.freedesktop_os_release()
    return {
        "memscope_version": report["memscope_version"],
        "memscope_commit": memscope_commit(),
        **report["system"],
        "distribution": release.get("PRETTY_NAME", "unknown"),
        "cpu": cpu_model(),
        "cpus": os.cpu_count(),
        "memory_bytes": os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES"),
        "transparent_huge_pages": huge_pages.read_text().strip() if huge_pages.exists() else None,
        "clang": command_output("clang++", "--version").splitlines()[0],
        "python": platform.python_version(),
        "sqlite": sqlite3.sqlite_version,
        "zero_marker_bytes": report["assumptions"]["zero_marker_bytes"],
        "repeats": repeats,
        "workload_sizes": sizes,
    }


def median_and_range(values):
    if not values:
        return "no data"
    text = f"{statistics.median(values):.2f}"
    low, high = f"{min(values):.2f}", f"{max(values):.2f}"
    return text if low == high else f"{text} ({low}–{high})"


def ratio_table(rows, page_class):
    lines = [
        "| Workload | Memory (MiB) | Zero page | BDI | FPC |",
        "|---|---:|---:|---:|---:|",
    ]
    for workload in dict.fromkeys(row["workload"] for row in rows):
        chosen = [r for r in rows if r["workload"] == workload and r["page_class"] == page_class]
        size = statistics.median(row["original_bytes"] for row in chosen) / 2**20
        cells = [
            median_and_range(
                [
                    row["compression_ratio"]
                    for row in chosen
                    if row["scheme"] == scheme and row["compression_ratio"] is not None
                ]
            )
            for scheme in SCHEMES
        ]
        lines.append(f"| {workload} | {size:.1f} | " + " | ".join(cells) + " |")
    return "\n".join(lines)


def summarise(rows, environment):
    settings = "\n".join(
        f"| {name.replace('_', ' ')} | {json.dumps(value) if isinstance(value, dict) else value} |"
        for name, value in environment.items()
    )
    return f"""# Results on {environment["architecture"]}

Compression ratio (original size / encoded size), counting all metadata. Higher is better, and
1.00 means nothing was saved. Each figure is the median of {environment["repeats"]} runs, with the
lowest and highest in brackets where they differ.

These ratios estimate storage only. They do not show that a program would run faster.

## The program's own memory (private anonymous)

{ratio_table(rows, HEADLINE_CLASS)}

## All memory captured

Adds file-backed and shared pages, such as program code and libraries. Pages shared between
programs are not deduplicated.

{ratio_table(rows, "total")}

## Setup

| Setting | Value |
|---|---|
{settings}
"""


def run_all(memscope, workloads, repeats, raw):
    """Repeats the whole list in turn, so that slow changes in the machine affect all alike."""
    rows = []
    report = None
    for run in range(1, repeats + 1):
        for workload in workloads:
            report = measure(memscope, workload, raw / f"{workload.name}-{run}.json")
            rows.extend(rows_from_report(workload.name, run, report))
            print(f"run {run}/{repeats}: {workload.name}", flush=True)
    return rows, report


def write_results(output, rows, environment):
    (output / "environment.json").write_text(json.dumps(environment, indent=2) + "\n")
    with (output / "runs.csv").open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=list(rows[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    (output / "summary.md").write_text(summarise(rows, environment))


def positive(text):
    value = int(text)
    if value < 1:
        raise argparse.ArgumentTypeError("must be at least 1")
    return value


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=pathlib.Path, default=ROOT / "build")
    parser.add_argument("--output", type=pathlib.Path, required=True)
    parser.add_argument("--repeats", type=positive, default=5)
    parser.add_argument(
        "--workload", action="append", help="run only names starting with this; may be repeated"
    )
    parser.add_argument("--quick", action="store_true", help="tiny data, to test the benchmark")
    return parser.parse_args()


def main():
    arguments = parse_arguments()
    build = arguments.build.resolve()
    sizes = QUICK if arguments.quick else FULL
    raw = arguments.output / "raw"
    raw.mkdir(parents=True, exist_ok=True)
    wanted = tuple(arguments.workload or [""])
    try:
        with tempfile.TemporaryDirectory() as folder:
            workloads = self_pausing_workloads(build, sizes)
            if any("compiler".startswith(name) or name.startswith("compiler") for name in wanted):
                workloads += compiler_workloads(pathlib.Path(folder), sizes)
            workloads = [workload for workload in workloads if workload.name.startswith(wanted)]
            if not workloads:
                raise BenchmarkError(f"no workload is called {' or '.join(wanted)}")
            rows, report = run_all(build / "memscope", workloads, arguments.repeats, raw)
    except (BenchmarkError, OSError, subprocess.SubprocessError) as error:
        sys.exit(f"run_benchmarks: {error}")
    write_results(
        arguments.output, rows, describe_environment(report, arguments.repeats, sizes)
    )
    print(f"Results: {arguments.output / 'summary.md'}")


if __name__ == "__main__":
    main()
