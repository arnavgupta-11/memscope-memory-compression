# Decisions

| Date | Decision | Reason |
|---|---|---|
| 2026-12-22 | Develop in a Lima VM on ARM64; use CI for x86-64 | The development machine is an Apple Silicon Mac. Emulation could alter the memory measured. |
| 2026-12-22 | Write BDI and FPC from the papers, not the CMU code | That code has no licence, only estimates sizes, and accepts deltas that cannot be decoded. |
| 2026-12-22 | Pause with SIGSTOP instead of attaching a debugger | It needs no special rights, stops every thread, and lets workloads choose their own checkpoint. |
| 2026-12-22 | Leave shared zero pages out of the ratios | They use no memory of their own, so counting them would inflate zero-page savings. |
| 2026-12-22 | Classify memory by page, not by mapping | Written pages of a private file mapping are really anonymous memory. |
| 2026-12-22 | Launch each workload in its own process group | Ending only the first process left programs it had started running. |
| 2026-12-22 | Use GoogleTest and nlohmann/json from Ubuntu packages | Both are widely used and permissively licensed. Hand-written JSON escaping is easy to get wrong. |
| 2026-12-22 | Decode and compare every captured line in every run | It proves results on real data, not only test data. Its time is kept out of the encoding time. |
| 2026-12-22 | Round only a line's data to 8-byte segments, not its tag | Rounding the tag too would charge an uncompressed 64-byte line for 72 bytes. |
| 2026-12-22 | Run the two sanitizers as separate builds | Together, under GCC 13, they made encoding about 300 times slower than either alone. |
| 2026-12-28 | Run benchmarks from a Python script, not a `memscope benchmark` command | The suite needs compilers, temporary files and tables. The measuring tool stays small and does not depend on them. |
| 2026-12-28 | Pause Clang at shares of its fastest compile time | Shares of the usual time could fall after a quicker compile had already ended. |
| 2026-12-28 | Leave address randomisation on, though it changes FPC results | It is how programs normally run. The effect is documented in SPEC.md. |
