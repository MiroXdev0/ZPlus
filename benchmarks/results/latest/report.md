# Z+ vs Python Performance Benchmark

Captured: 2026-11-28T10:14:17.862033+00:00

## Environment

- CPU: Intel(R) Xeon(R) CPU           X5660  @ 2.80GHz
- Logical processors: 12
- RAM: 16.00 GiB total; 9.58 GiB available at capture
- Operating system: Windows-11-10.0.26300-SP0
- Python: 3.13.15
- Z+ compiler: Z+ Compiler 1.4.0
- Compiler build configuration: Release
- Compiler executable: `C:\Users\miros\OneDrive\Desktop\Projects\Z+ compiler\bin\zp.exe`

## Methodology

Each timing is process wall-clock time measured with `time.perf_counter_ns()` and includes process startup, source loading, and (for `zp run`) interpreter/compiler startup. It is not pure function execution time. Native compilation is measured separately and excluded from execution timings. Every timed run is a fresh process.

- Warm-ups per available mode: 2
- Measured runs per mode: 5
- Timeout per process: 120.0 s
- Checksums are checked against a separately computed deterministic reference before any run is accepted.
- Python and Z+ use the same loop counts and arithmetic expressions for each workload. Z+ prints its expected checksum only if its computed numeric checksum matches; otherwise it emits `CHECKSUM_ERROR`.
- Native compile failures are recorded as unsupported with the original diagnostic; there is no interpreter fallback.

Workloads: arithmetic/modulo accumulation; mixed fractional/integer arithmetic; function calls; conditional branches; combined scalar work; indexed array updates; mutable struct-field updates; and repeated managed-array allocation.

## Results

| Workload | Iterations | Checksum | Z+ Interpreter | Z+ Native | Python | C++ O2 | C++ O3 | Native vs C++ O2 | Native vs C++ O3 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| arithmetic | 50000 | 2399670 | 169.746 ms | 35.880 ms | 99.171 ms | 44.659 ms | 81.883 ms | 1.245× | 2.282× |
| mixed | 10000 | 155000 | 104.388 ms | 46.490 ms | 111.558 ms | 52.869 ms | 44.142 ms | 1.137× | 0.950× |
| functions | 50000 | 2492250 | 167.172 ms | 36.094 ms | 94.327 ms | 45.200 ms | 46.546 ms | 1.252× | 1.290× |
| branching | 50000 | 3124925000 | 138.765 ms | 35.560 ms | 90.899 ms | 43.455 ms | 43.181 ms | 1.222× | 1.214× |
| combined | 50000 | 3034241 | 225.525 ms | 37.035 ms | 113.601 ms | 45.397 ms | 45.632 ms | 1.226× | 1.232× |
| arrays | 10000 | 29994 | 70.350 ms | 54.542 ms | 79.033 ms | 46.757 ms | 45.987 ms | 0.857× | 0.843× |
| structs | 10000 | 39994 | 64.495 ms | 57.887 ms | 82.079 ms | 46.257 ms | 44.854 ms | 0.799× | 0.775× |
| memory | 10000 | 69995 | 74.407 ms | 54.195 ms | 82.159 ms | 44.505 ms | 45.775 ms | 0.821× | 0.845× |
| tight_loop | 1000000 | 1499999500000 | 996.143 ms | 40.629 ms | 308.143 ms | 44.425 ms | 44.696 ms | 1.093× | 1.100× |
| recursion | 50000 | 1191560 | 554.111 ms | 38.477 ms | 116.061 ms | 44.925 ms | 44.334 ms | 1.168× | 1.152× |

## Compilation

| Workload | Native compile wall time | Compile status |
|---|---:|---|
| arithmetic | 62.628 ms | success |
| mixed | 165.397 ms | success |
| functions | 63.502 ms | success |
| branching | 62.887 ms | success |
| combined | 63.016 ms | success |
| arrays | 83.322 ms | success |
| structs | 72.905 ms | success |
| memory | 72.379 ms | success |
| tight_loop | 63.137 ms | success |
| recursion | 63.150 ms | success |

## Run statistics

### arithmetic

- interpreter: min 115.637 ms; max 326.129 ms; mean 185.721 ms; median 169.746 ms; standard deviation 84.639 ms; complete.
- native: min 35.278 ms; max 160.079 ms; mean 60.904 ms; median 35.880 ms; standard deviation 55.451 ms; complete.
- python: min 95.211 ms; max 271.903 ms; mean 138.948 ms; median 99.171 ms; standard deviation 75.912 ms; complete.
- cpp_O2: min 44.214 ms; max 45.438 ms; mean 44.711 ms; median 44.659 ms; standard deviation 0.493 ms; complete.
- cpp_O3: min 47.281 ms; max 95.975 ms; mean 75.025 ms; median 81.883 ms; standard deviation 22.600 ms; complete.

### mixed

- interpreter: min 83.252 ms; max 124.215 ms; mean 102.479 ms; median 104.388 ms; standard deviation 15.730 ms; complete.
- native: min 46.109 ms; max 54.066 ms; mean 47.925 ms; median 46.490 ms; standard deviation 3.445 ms; complete.
- python: min 95.411 ms; max 126.375 ms; mean 109.713 ms; median 111.558 ms; standard deviation 13.513 ms; complete.
- cpp_O2: min 45.720 ms; max 70.343 ms; mean 54.956 ms; median 52.869 ms; standard deviation 9.305 ms; complete.
- cpp_O3: min 43.269 ms; max 44.612 ms; mean 44.034 ms; median 44.142 ms; standard deviation 0.587 ms; complete.

### functions

- interpreter: min 166.247 ms; max 169.820 ms; mean 167.612 ms; median 167.172 ms; standard deviation 1.405 ms; complete.
- native: min 35.830 ms; max 39.075 ms; mean 36.626 ms; median 36.094 ms; standard deviation 1.374 ms; complete.
- python: min 93.316 ms; max 96.375 ms; mean 94.728 ms; median 94.327 ms; standard deviation 1.283 ms; complete.
- cpp_O2: min 43.444 ms; max 48.553 ms; mean 45.761 ms; median 45.200 ms; standard deviation 2.117 ms; complete.
- cpp_O3: min 43.804 ms; max 48.347 ms; mean 45.961 ms; median 46.546 ms; standard deviation 1.987 ms; complete.

### branching

- interpreter: min 134.639 ms; max 144.908 ms; mean 138.835 ms; median 138.765 ms; standard deviation 3.795 ms; complete.
- native: min 34.804 ms; max 35.590 ms; mean 35.283 ms; median 35.560 ms; standard deviation 0.405 ms; complete.
- python: min 90.035 ms; max 92.522 ms; mean 91.036 ms; median 90.899 ms; standard deviation 1.065 ms; complete.
- cpp_O2: min 43.299 ms; max 46.223 ms; mean 44.468 ms; median 43.455 ms; standard deviation 1.502 ms; complete.
- cpp_O3: min 42.896 ms; max 45.723 ms; mean 43.661 ms; median 43.181 ms; standard deviation 1.168 ms; complete.

### combined

- interpreter: min 221.653 ms; max 264.196 ms; mean 233.117 ms; median 225.525 ms; standard deviation 17.779 ms; complete.
- native: min 36.332 ms; max 37.597 ms; mean 36.957 ms; median 37.035 ms; standard deviation 0.601 ms; complete.
- python: min 106.680 ms; max 115.983 ms; mean 112.826 ms; median 113.601 ms; standard deviation 3.811 ms; complete.
- cpp_O2: min 44.488 ms; max 47.161 ms; mean 45.789 ms; median 45.397 ms; standard deviation 1.117 ms; complete.
- cpp_O3: min 44.386 ms; max 47.473 ms; mean 45.805 ms; median 45.632 ms; standard deviation 1.412 ms; complete.

### arrays

- interpreter: min 68.379 ms; max 74.446 ms; mean 71.465 ms; median 70.350 ms; standard deviation 2.784 ms; complete.
- native: min 49.613 ms; max 84.319 ms; mean 58.623 ms; median 54.542 ms; standard deviation 14.591 ms; complete.
- python: min 78.300 ms; max 115.254 ms; mean 86.714 ms; median 79.033 ms; standard deviation 16.025 ms; complete.
- cpp_O2: min 43.410 ms; max 63.268 ms; mean 49.139 ms; median 46.757 ms; standard deviation 8.029 ms; complete.
- cpp_O3: min 43.408 ms; max 47.204 ms; mean 45.389 ms; median 45.987 ms; standard deviation 1.727 ms; complete.

### structs

- interpreter: min 64.349 ms; max 65.775 ms; mean 64.904 ms; median 64.495 ms; standard deviation 0.652 ms; complete.
- native: min 48.247 ms; max 64.550 ms; mean 57.553 ms; median 57.887 ms; standard deviation 5.898 ms; complete.
- python: min 77.008 ms; max 117.796 ms; mean 88.384 ms; median 82.079 ms; standard deviation 16.899 ms; complete.
- cpp_O2: min 43.834 ms; max 48.150 ms; mean 45.957 ms; median 46.257 ms; standard deviation 2.025 ms; complete.
- cpp_O3: min 43.269 ms; max 58.400 ms; mean 48.383 ms; median 44.854 ms; standard deviation 6.595 ms; complete.

### memory

- interpreter: min 73.479 ms; max 75.572 ms; mean 74.395 ms; median 74.407 ms; standard deviation 0.795 ms; complete.
- native: min 53.549 ms; max 97.300 ms; mean 65.448 ms; median 54.195 ms; standard deviation 18.828 ms; complete.
- python: min 79.362 ms; max 117.054 ms; mean 88.445 ms; median 82.159 ms; standard deviation 16.037 ms; complete.
- cpp_O2: min 44.060 ms; max 45.190 ms; mean 44.637 ms; median 44.505 ms; standard deviation 0.523 ms; complete.
- cpp_O3: min 43.600 ms; max 49.825 ms; mean 45.902 ms; median 45.775 ms; standard deviation 2.400 ms; complete.

### tight_loop

- interpreter: min 985.078 ms; max 1075.756 ms; mean 1009.911 ms; median 996.143 ms; standard deviation 37.136 ms; complete.
- native: min 39.940 ms; max 40.907 ms; mean 40.492 ms; median 40.629 ms; standard deviation 0.376 ms; complete.
- python: min 300.956 ms; max 340.235 ms; mean 313.662 ms; median 308.143 ms; standard deviation 16.008 ms; complete.
- cpp_O2: min 43.835 ms; max 44.592 ms; mean 44.308 ms; median 44.425 ms; standard deviation 0.319 ms; complete.
- cpp_O3: min 44.575 ms; max 47.640 ms; mean 45.262 ms; median 44.696 ms; standard deviation 1.331 ms; complete.

### recursion

- interpreter: min 552.644 ms; max 561.315 ms; mean 555.070 ms; median 554.111 ms; standard deviation 3.557 ms; complete.
- native: min 38.269 ms; max 38.810 ms; mean 38.513 ms; median 38.477 ms; standard deviation 0.205 ms; complete.
- python: min 114.969 ms; max 117.732 ms; mean 116.247 ms; median 116.061 ms; standard deviation 1.027 ms; complete.
- cpp_O2: min 44.498 ms; max 47.405 ms; mean 45.706 ms; median 44.925 ms; standard deviation 1.387 ms; complete.
- cpp_O3: min 44.107 ms; max 47.138 ms; mean 44.876 ms; median 44.334 ms; standard deviation 1.279 ms; complete.

## Analysis

The speedup column is Python median divided by the corresponding Z+ median; above 1.0× means Z+ was faster for this process-level measurement. The native/interpreter ratio is computed the same way. All comparisons are withheld unless all requested warm-ups and measured runs for all three modes pass checksum validation.

- Native Z+ median speedup over Python ranged from 1.42× to 7.58× across the checksum-verified comparable workloads; its largest ratio was on `tight_loop`.
- The Z+ interpreter was slower than Python in all comparable workloads: its Python-relative ratios ranged from 0.209× to 1.273×. The weakest ratio was `recursion` (4.77× slower than Python); `structs` was its strongest result.
- The function-call and combined workloads have higher interpreter medians than arithmetic-only. This is consistent with the interpreter paying additional call/dispatch and branch work, but the workloads do more total work and do not isolate a per-call cost.
- Native executable medians are process-level measurements and include startup. Their apparent advantage over Python therefore reflects both startup and workload execution; this harness does not isolate pure loop throughput.
- Native compilation was measured separately. These compilation durations do not establish a compiler performance bottleneck, and are not part of any speedup ratio.
- Native compilation and execution support is reported per workload; no unsupported operation is routed through interpreter execution.

These deterministic synthetic loops do not establish general application performance. Per-workload summary statistics, statuses, diagnostics, and every raw process measurement are in `results.json`, `results.csv`, and `summary.csv`.

## Conclusion

No universal performance claim is made. Conclusions are limited to the successfully measured workloads and this machine/configuration. Native support limitations and all failed or timed-out runs are recorded explicitly; unavailable results are not estimated.
