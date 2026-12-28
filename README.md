# MemScope

Measures how compressible the memory of real Linux applications is under
hardware-style compression: zero-page detection, Base-Delta-Immediate and Frequent
Pattern Compression. See [SPEC.md](SPEC.md) for the design.

**Status:** early development. `memscope run` measures a program with zero-page detection,
BDI and FPC, and writes a JSON report. A benchmark suite runs it on
compiler, Python and SQLite workloads. Plots are not built yet.
Decisions and their reasons are in [DECISIONS.md](DECISIONS.md).

## Results so far

Compression ratio of each program's own memory on ARM64 Linux, counting all metadata. Each
figure is the median of 5 runs.

| Workload | Zero page | BDI | FPC |
|---|---:|---:|---:|
| Python, records in dictionaries | 1.01 | 1.36 | 1.61 |
| Python, packed numeric arrays | 1.00 | 1.42 | 1.48 |
| SQLite, order database | 1.00 | 1.09 | 1.20 |
| Clang, halfway through a compile | 1.00 | 1.22 | 1.43 |

FPC saved the most on all four, and zero-page detection saved almost nothing. These are
estimates of storage, not speed, for one set of workloads on one machine. The
[full results](results/aarch64/summary.md) add ranges, the synthetic data and the setup.

## Use it

On Linux, after building:

```bash
memscope run --pause-after 500 --output report.json -- python3 my_script.py
```

MemScope launches the command, pauses it, measures its memory and then ends it. The pause
comes after the given delay, or earlier if the program stops itself with `SIGSTOP`. Run
`memscope --help` for all options.

Good to know:

- Only the launched process is measured, not programs it starts. Launch the program itself
  rather than a wrapper script.
- The command cannot read from the terminal. Redirect its input if it needs any.
- If you interrupt MemScope, the command ends, but programs it started may keep running.
- The report holds statistics, not memory contents. It does include the full command, so
  check that for secrets or personal details before sharing it.
- Linux 6.7 or later is needed to separate memory that was read but never written.

## Run the benchmarks

On Linux, after building (takes a few minutes; close other programs first):

```bash
benchmarks/run_benchmarks.py --output results/my-machine
```

On a Mac, `scripts/vm-benchmark.sh` does the same in the VM described below and saves to
`results/aarch64`. Each run produces `summary.md`, `runs.csv` with every measurement, and
`environment.json`. Add `--workload sqlite` to run part of the suite.

## Check it on a Mac

Capture needs Linux, so the checks run in a [Lima](https://lima-vm.io) virtual machine.
Set it up once:

```bash
brew install lima
limactl start --name=memscope --cpus=4 --memory=4 --disk=20 --containerd=none --mount-none --tty=false template:ubuntu-24.04
limactl shell --workdir / memscope sudo apt-get update
limactl shell --workdir / memscope sudo apt-get install -y --no-install-recommends g++ cmake ninja-build clang-format clang-tidy libgtest-dev nlohmann-json3-dev clang libsqlite3-dev
```

Then run formatting, lint, build, tests and sanitizer tests:

```bash
scripts/vm-check.sh
```

The VM cannot see your Mac's files; the script copies the source in each time. Stop the
VM with `limactl stop memscope`, or remove it with `limactl delete memscope`.

## Check it on Linux

Install the packages listed above (Ubuntu 24.04 names), then run `scripts/check.sh`.
Root is not needed.

## Licence

[Apache License 2.0](LICENSE). The BDI and FPC encoders were written from the published
papers, which are listed in [SPEC.md](SPEC.md#references).
