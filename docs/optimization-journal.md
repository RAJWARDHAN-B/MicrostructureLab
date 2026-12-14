# Optimization journal

## Phase 2: best-price caching

Local exploratory measurements on 2026-12-14 used the `bench` CMake preset
(`RelWithDebInfo`, `-march=native`, LTO) in the Ubuntu 24.04 Docker image on
an Intel Core i7-9750H host. Google Benchmark reported 7 available CPUs at
2592 MHz. The host was not isolated, and each row is from a single run with
`--benchmark_min_time=0.2s`; these are not production latency results.

The best-price benchmark obtains both bid and ask per iteration. Its reported
CPU time fell from 22.7 ns to 5.56 ns for the open-addressing book after
caching the extreme occupied prices. The later run measured:

| Benchmark | ReferenceBook CPU | Open-addressing book CPU | Paged-index book CPU |
|---|---:|---:|---:|
| Add, batch of 256 | 40,760 ns | 24,973 ns | 23,189 ns |
| Cancel | 15.7 ns | 8.33 ns | 12.5 ns |
| Execute | 12.8 ns | 8.48 ns | 12.5 ns |
| Replace | 204 ns | 64.3 ns | 72.6 ns |
| Best bid and ask | 1.84 ns | 5.56 ns | 5.63 ns |
| Mixed iteration | 101 ns | 35.6 ns | 41.3 ns |

These are synthetic microbenchmarks, not real-feed replay, latency percentiles,
or evidence of the roadmap's 10–50x goal. Add measures batches and the mixed
workload performs varying numbers of operations per iteration. Compare the
same row between implementations, rather than treating every row as one order.
The benchmark does not establish an unconditional zero-allocation guarantee.

## Phase 2: allocation-free sparse levels, page arena, in-place recenter

Same machine and preset as above, `--benchmark_min_time=0.2s
--benchmark_repetitions=5`; values are median CPU time. Most rows have a
coefficient of variation below 3%. The exception is reference-book Cancel, at 17%.

| Benchmark | ReferenceBook | Open-addressing book | Paged-index book |
|---|---:|---:|---:|
| Add, batch of 256 | 36,714 ns | 22,403 ns | 26,122 ns |
| Cancel | 13.7 ns | 14.4 ns | 15.4 ns |
| Execute | 12.7 ns | 14.0 ns | 15.5 ns |
| Replace | 156 ns | 68.0 ns | 99.2 ns |
| Best bid and ask | 1.60 ns | 9.97 ns | 9.28 ns |
| Mixed iteration | 92.7 ns | 37.2 ns | 51.2 ns |

Observations:

- The open-addressing book is ~2.5x faster than the reference on the mixed
  workload and ~2.3x on replace. Cancel and execute are now roughly equal to
  the reference, and best bid+ask is ~6x slower than `std::map`'s cached
  `begin()`.
- Compared with the previous (allocating) build, cancel, execute and
  best-price got slower: 8.3 → 14.4 ns, 8.5 → 14.0 ns and 5.6 → 10.0 ns. The
  earlier numbers were single runs, so part of the gap may be noise. The likely
  causes are the extra presence bitmap, which must be maintained, and
  `OrderBook` reading the best level's quantity through `find()` instead of a
  cached top-of-book.
- Open addressing wins every row except best-price against the paged index;
  see `docs/adr/0002-order-index-policy.md`.
- The roadmap's 10–50x goal is **not** met. The follow-up work is to cache the
  full top-of-book (price, quantity, count), avoid redundant `find()` calls in
  cancel/execute, and profile with `perf`. It is carried into Phase 6 (latency
  engineering), where proper tail-latency measurement exists.

## Phase 2: differential soak (exit gate)

`scripts/run_differential_soak.sh build/<preset>` used 100 seeds × 10⁶
operations, so 10⁸ operations per index policy. The dump interval was 10,000,
and both policies were compared against `ReferenceBook` in each run:

| Build | Result | Wall time (7 parallel jobs) |
|---|---|---:|
| ASan | passed | 455 s |
| UBSan (`-fno-sanitize-recover`) | passed | 224 s |
