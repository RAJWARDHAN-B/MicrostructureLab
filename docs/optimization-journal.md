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

## Phase 3: matching benchmarks

The initial Docker run (native `bench` preset, five repetitions) reported
13,449 ns for cancel, 13,714 ns for passive add, and 13,658 / 14,226 /
14,768 ns for an incoming order with 1 / 5 / 20 fills (median CPU time).
The original harness paused and resumed timing for every request. These
results are not a latency baseline: timer overhead can swamp a short request.

The revised harness times 1,024 requests per batch and pauses only for
cleanup or replenishment between batches. Google Benchmark normalizes the
reported times per request; the aggressive cases each include all fills for
one incoming order. The 2026-12-15 Docker run used the default open-addressing
book, native `bench` preset, `--benchmark_min_time=0.2s`, and five repetitions.

| Request | Median wall time | Median CPU time |
|---|---:|---:|
| Passive add | 66.8 ns | 67.0 ns |
| Aggressive order, 1 fill | 96.2 ns | 96.4 ns |
| Aggressive order, 5 fills | 342 ns | 340 ns |
| Aggressive order, 20 fills | 1,301 ns | 1,300 ns |
| Cancel | 53.7 ns | 54.0 ns |

These are synthetic per-request microbenchmarks, not tail latencies or a
before/after engine speedup. Batching changed both the timing overhead and the
number of resting orders.

## Phase 3: matching soak (exit gate)

[The matching soak](../scripts/run_matching_soak.sh) ran seeds 1 through 10
with 1,000,000 requests per seed and a dump interval of 10,000. Each preset
compared the `ReferenceBook`-backed matcher against both optimized index
policies, for 10 million requests per policy.

| Build | Result | Wall time |
|---|---|---:|
| ASan | passed | 59 s |
| UBSan (`-fno-sanitize-recover=undefined`) | passed | 42 s |

## Phase 4: ITCH parser baseline

`mlab_itch_bench` parses 1,024 Add + Execute pairs (2,048 messages) held in
memory, using `KeepRunningBatch`, so each reported time is per message. There
are no book updates and no file I/O. Native `bench` preset, five repetitions.

| Metric | Median |
|---|---:|
| Time per message | 30.2 ns |
| Messages per second | 33.1 M |
| Throughput | 1.09 GiB/s |

This is about twice the 15 ns/message target. Possible improvements include
loading fields with fixed-width big-endian reads and removing per-message
handler branches.

Fuzzing: `itch_parser_fuzz` (Clang 18, libFuzzer + ASan + UBSan, parser plus
replay adapter, seeded from `mlab-gen`) ran 181,345 inputs in 31 s with no
crashes.
