# MemScope specification

Status: approved 2026-12-22

## 1. Goal

Measure how compressible the memory of real Linux applications is under three
hardware-style schemes: zero-page detection, Base-Delta-Immediate (BDI) and
Frequent Pattern Compression (FPC).

MemScope launches a workload, pauses it, copies its resident pages, encodes them
and reports the sizes. It estimates potential storage savings. It does not
compress live memory or show that an application would run faster.

Stage (assumed): public portfolio and research project. Full testing and
documentation; no production deployment work.

## 2. Platforms

| Use | Platform |
|---|---|
| Development and ARM64 results | Linux VM (Lima) on an Apple Silicon Mac |
| Automated tests and x86-64 results | GitHub Actions hosted Linux runner |

- The compression library is plain C++20 and also builds on macOS. Capture is Linux-only.
- x86-64 emulation on the Mac is not used, since it could alter the memory measured.
- ARM64 and x86-64 results are never merged. Each is labelled with its architecture.
- Unverified: that the hosted runner permits capture of a child process. Step 1 of
  the plan tests this. If it does not, published results are ARM64 only.

## 3. User flows

```text
memscope system-info                     Show kernel, CPU, page size, capture support
memscope run [options] -- <command>      Launch, pause, capture, analyse, report
memscope analyze <snapshot>              Re-analyse a saved snapshot
benchmarks/run_benchmarks.py             Run the benchmark workloads and summarise them
```

Reports are written as JSON (full detail), CSV (one row per workload, region and
scheme) and Markdown (summary). Python scripts draw the plots from the CSV/JSON.

## 4. Capture

1. Launch the workload as a child process.
2. Stop it at a checkpoint and confirm that every thread has stopped.
3. Read `maps` and `smaps` for regions, and `pagemap` for which pages are present.
4. Copy present pages with `process_vm_readv()`, one page per request segment.
5. Encode pages as they are read, without holding the whole process in memory.
6. Resume the workload, or end it if no more samples are needed.

Rules:

- Page size comes from the system, never a constant.
- Non-present and swapped pages are skipped and counted, not read.
- Partial and failed reads are counted by reason and never enter the ratios.
- No root needed. Permission failures are reported, not worked around.
- Only processes MemScope launched can be captured.
- If MemScope fails or is interrupted, it must not leave a paused child behind.

**Checkpoints.** Python, SQLite and synthetic workloads signal when they are
ready. Clang cannot, so it is paused at several points across repeated runs and
the spread is reported. Clang's compiler process is run directly, so that a
wrapper process is not measured by mistake.

MemScope pauses at the workload's own signal (it stops itself with SIGSTOP) or after
`--pause-after`, whichever comes first, and records which one happened.

**Regions.** Pages are classified one by one, because writing to a private file mapping
gives the process an anonymous copy of just that page. Results are kept separately for private anonymous, private
file-backed and shared memory. The headline is private anonymous memory; the
total is shown beside it. Shared pages are not deduplicated. Huge-page use is
recorded, but analysis is always in base pages.

**Shared zero page.** Linux backs all memory that was read but never written with one
shared page of zeros. Such pages use no memory of their own, so they are counted
separately and left out of every ratio. Identifying them needs Linux 6.7 or later; on
older kernels the report says they could not be separated.

**Kernel-supplied pages** such as `[vdso]` are not the application's memory and are left out.

## 5. Encoding and size rules

All sizes are counted in **bits** and converted to bytes only for reporting.
Lines are 64 bytes. Words are little-endian. Three figures are reported:

- **Payload only:** encoded data without metadata.
- **With metadata (headline):** everything needed to decode the line.
- **8-byte segments:** each line's data and mask rounded up to whole 8-byte
  segments, as in the paper's cache. BDI's mode tag and FPC's line flag are added without
  rounding, because such a cache keeps them apart from the data.

The encoder picks the smallest size *with metadata*. All three figures describe
that same choice.

### Zero page

An all-zero page costs a configurable marker (default 8 bytes, a modelling
assumption). Every other page is stored raw, plus 1 flag bit.

### BDI

Follows Table 2 and section 5.1 of the PACT 2012 paper.

| Mode | Payload (bytes) | Tag + mask (bits) | Total (bytes) |
|---|---:|---:|---:|
| Zeros | 1 | 4 + 0 | 1.5 |
| Repeated 8-byte value | 8 | 4 + 0 | 8.5 |
| Base 8, delta 1 | 16 | 4 + 8 | 17.5 |
| Base 8, delta 2 | 24 | 4 + 8 | 25.5 |
| Base 8, delta 4 | 40 | 4 + 8 | 41.5 |
| Base 4, delta 1 | 20 | 4 + 16 | 22.5 |
| Base 4, delta 2 | 36 | 4 + 16 | 38.5 |
| Base 2, delta 1 | 34 | 4 + 32 | 38.5 |
| Uncompressed | 64 | 4 + 0 | 64.5 |

- Two bases: an implicit zero, and the first word that does not fit the zero base.
- The mask holds one bit per word saying which base it uses.
- Deltas are signed two's complement (one byte holds -128 to 127) and wrap at the
  word width.
- The two 38.5-byte modes tie; base 2 delta 1 is used because its payload is smaller.
- The paper's table omits the tag and mask, so our headline ratios will be lower
  than ones calculated from that table.

### FPC

Follows Table 1 of Technical Report 1500. Each entry has a 3-bit prefix.

| Prefix | Pattern | Data bits |
|---|---|---:|
| 000 | Run of 1 to 8 zero words | 3 |
| 001 | 4-bit sign-extended | 4 |
| 010 | Byte sign-extended | 8 |
| 011 | Halfword sign-extended | 16 |
| 100 | Halfword padded with a zero halfword | 16 |
| 101 | Two halfwords, each a sign-extended byte | 16 |
| 110 | Repeated bytes | 8 |
| 111 | Uncompressed word | 32 |

- An all-zero line needs two runs.
- The 3-bit run length counts as data, as in the paper's table. Prefixes and the line's
  flag count as metadata.
- Pattern counts cover compressed lines only, since a raw line stores no patterns.
- Prefix 100: the paper does not say which half is zero. We use a zero **lower** half.
- Each line has 1 extra flag bit, so that a line which would grow can be stored raw.
- When several patterns match, the smallest is used.

### Interface

`encode(line)` returns the mode, the encoded bits and the size breakdown.
`decode(encoded)` returns the original 64 bytes. Reported sizes come from the
encoded output, so they cannot drift from what the encoder produces. Schemes are
identified by an enum, not a string.

### Metrics

- Ratio = total original bytes / total encoded bytes. Page ratios are never
  averaged to get a workload ratio.
- Also reported: savings, page-ratio minimum, median and P95, counts of pages
  captured and skipped, BDI mode and FPC pattern counts.
- Capture time and each scheme's encoding time are reported separately.

## 6. Workloads

| Workload | Content |
|---|---|
| Synthetic | Zeros, small integers, pointers, repeated values, random bytes. Known contents, used for validation. |
| Compiler | Clang compiling a generated, template-heavy C++ file, paused at 25%, 50% and 75% of its fastest compile time |
| Python | Two separate programs: records in dictionaries, and packed numeric arrays |
| SQLite | Inserts, index creation, transactions and repeated queries in one process |

Generated data uses fixed seeds. Each workload runs at least 5 times; the median
and range are reported. Address randomisation stays on, as in normal use.
Kernel, CPU, page size, tool versions, parameters and MemScope commit are recorded.

The whole list is run in turn and then repeated, so that slow changes in the machine
affect every workload alike. A run counts only if the pause came from where it should:
the workload itself, or the timer for Clang.

**Address placement affects FPC.** ARM64 Linux can randomise addresses over a much wider
range than x86-64. The upper half of a pointer then rarely matches an FPC pattern. In a
test with identical pointer data, FPC gave 1.00 with randomisation and 1.19 without, while
BDI gave 1.55 both times. Compare FPC between architectures with this in mind.

## 7. Data and safety

- Snapshots can contain secrets. Saving one is opt-in, the file is readable only
  by its owner, and snapshots are ignored by Git.
- Reports contain statistics, never page contents. Paths and command lines are
  checked for personal details before results are published.
- Snapshot files are treated as untrusted input: header, version and sizes are
  validated before use.
- The CMU reference code is not copied, because it has no licence. It is also not
  used to check results: it only estimates sizes, and it accepts deltas up to
  +/-255 as one byte, which cannot be decoded.

## 8. Edge cases

- Workload exits, crashes or hangs before its checkpoint.
- Region disappears or changes between reading `maps` and copying pages.
- Special regions that cannot be read, such as `[vvar]`.
- Process with no eligible pages: report "no data", not a ratio.
- Values at the limits of each delta and pattern width, and wrap-around.
- Truncated or corrupt snapshot file.

## 9. How we will check it

- **Real data:** every line captured in every run is decoded and compared with the
  original. The run stops if any line differs.
- **Round trip:** every encoded line decodes to the original, over hand-written
  cases, each mode's limits and a large set of seeded random lines.
- **Sizes:** each mode is checked against the tables above.
- **Capture:** a helper program fills pages with known patterns; captured bytes
  must match exactly, and untouched pages must be reported as not present.
- **Known answers:** ratios measured for the synthetic workloads must match sizes worked
  out by hand from the tables above.
- **Failure:** partial reads, early exit and interruption each have a test.
- **Memory safety:** tests also run under address and undefined-behaviour sanitizers.
- One command runs formatting, lint, build and tests, locally and in CI.

## 10. Build order

1. Capture test: launch, pause, read and resume a known program, in the VM and on CI.
2. Thin end-to-end version: that program, zero-page detection, JSON report.
3. BDI with decoder and tests.
4. FPC with decoder and tests.
5. Region tracking, `smaps` data, failure handling and snapshots.
6. Workloads, repeated runs, CSV, Markdown and plots.
7. README, methodology, limitations and measured results.

Folders are created when they have something in them, not all at the start.

## 11. Out of scope

Verilog and FPGA work, PostgreSQL, capturing arbitrary PIDs, physical-page
deduplication, other compression schemes, and claims about application speed.

## References

- Pekhimenko et al., *Base-Delta-Immediate Compression: Practical Data Compression
  for On-Chip Caches*, PACT 2012.
- Alameldeen and Wood, *Frequent Pattern Compression: A Significance-Based
  Compression Scheme for L2 Caches*, UW-Madison Technical Report 1500, 2004.
