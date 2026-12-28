# Results on aarch64

Compression ratio (original size / encoded size), counting all metadata. Higher is better, and
1.00 means nothing was saved. Each figure is the median of 5 runs, with the
lowest and highest in brackets where they differ.

These ratios estimate storage only. They do not show that a program would run faster.

## The program's own memory (private anonymous)

| Workload | Memory (MiB) | Zero page | BDI | FPC |
|---|---:|---:|---:|---:|
| synthetic-zeros | 64.2 | 207.99 (207.99–210.64) | 40.83 (40.83–40.84) | 37.52 |
| synthetic-small-integers | 64.2 | 1.00 | 2.84 | 2.98 |
| synthetic-pointers | 64.2 | 1.00 | 1.54 | 1.00 (1.00–1.18) |
| synthetic-repeated-values | 64.2 | 1.00 | 7.49 | 1.00 |
| synthetic-random | 64.2 | 1.00 | 0.99 | 1.00 |
| python-objects | 69.9 | 1.01 | 1.36 | 1.61 (1.61–1.63) |
| python-numbers | 66.4 | 1.00 | 1.42 | 1.48 |
| sqlite | 35.7 | 1.00 | 1.09 | 1.20 |
| compiler-25% | 73.9 | 1.00 | 1.18 | 1.39 (1.38–1.39) |
| compiler-50% | 69.6 | 1.00 | 1.22 (1.22–1.24) | 1.43 (1.42–1.43) |
| compiler-75% | 70.2 | 1.00 | 1.23 (1.22–1.24) | 1.43 (1.42–1.44) |

## All memory captured

Adds file-backed and shared pages, such as program code and libraries. Pages shared between
programs are not deduplicated.

| Workload | Memory (MiB) | Zero page | BDI | FPC |
|---|---:|---:|---:|---:|
| synthetic-zeros | 66.7 | 23.59 (23.59–23.62) | 16.93 | 16.86 |
| synthetic-small-integers | 66.7 | 1.00 | 2.67 (2.67–2.68) | 2.80 |
| synthetic-pointers | 66.7 | 1.00 | 1.52 | 1.00 (1.00–1.18) |
| synthetic-repeated-values | 66.7 | 1.00 | 6.10 | 1.00 |
| synthetic-random | 66.7 | 1.00 | 1.00 | 1.00 |
| python-objects | 76.0 | 1.01 | 1.33 | 1.55 (1.55–1.57) |
| python-numbers | 72.4 | 1.00 | 1.39 | 1.44 |
| sqlite | 39.6 | 1.00 | 1.09 | 1.19 |
| compiler-25% | 149.4 | 1.00 | 1.12 | 1.23 |
| compiler-50% | 151.4 | 1.00 | 1.13 (1.13–1.14) | 1.23 |
| compiler-75% | 152.7 | 1.00 | 1.14 (1.13–1.14) | 1.23 (1.22–1.23) |

## Setup

| Setting | Value |
|---|---|
| memscope version | 0.1.0 |
| memscope commit | 8ef8228 |
| kernel | 6.8.0-147-generic |
| architecture | aarch64 |
| page size | 4096 |
| distribution | Ubuntu 24.04.5 LTS |
| cpu | Apple |
| cpus | 4 |
| memory bytes | 4093874176 |
| transparent huge pages | always [madvise] never |
| clang | Ubuntu clang version 18.1.3 (1ubuntu1) |
| python | 3.12.3 |
| sqlite | 3.45.1 |
| zero marker bytes | 8 |
| repeats | 5 |
| workload sizes | {"megabytes": 64, "objects": 150000, "numbers": 4000000, "orders": 300000, "units": 12} |
