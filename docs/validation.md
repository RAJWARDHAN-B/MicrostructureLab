# ITCH Validation Status

## Current evidence

- The parser and CLI tests, including the timestamped snapshot and final-state
  golden replay, passed under ASan and UBSan (2/2 each).
- The CLI test including the resting-order summary passed under ASan and UBSan
  (2/2 parser and CLI tests each).
- A local Clang 18 libFuzzer run, seeded with `mlab-gen`, exercised 181,345
  inputs in 31 seconds without a crash.
- The parser-only benchmark measured a median of 30.2 ns/message, 33.1 million
  messages/second, and 1.09 GiB/s over an in-memory Add/Execute stream. It does
  not include file I/O or book updates; the 15 ns/message target was not met.
- The deterministic synthetic fixture and its replay smoke test provide a
  small end-to-end check. They do not establish correctness against a real
  exchange day.

## Deferred full-day validation

The multi-gigabyte NASDAQ sample download and full-day replay are deferred and
run in parallel with Phase 5. No real-day validation result is claimed yet.

Runbook (about 15 GB of free disk; give Docker 6–8 GB of memory):

```bash
# 1. Download, verify NASDAQ's published MD5, decompress (host)
bash scripts/fetch_itch.sh

# 2. Independent Python message counts, read from the .gz (host)
python3 scripts/itch_count.py data/12302019.NASDAQ_ITCH50.gz > data/python-counts.txt

# 3. Optimized replay (Docker, separate build directory)
cmake --preset release -B build/replay-release
cmake --build build/replay-release --parallel --target mlab-replay
./build/replay-release/mlab-replay data/12302019.NASDAQ_ITCH50 --type-counts > data/cpp-counts.txt
./build/replay-release/mlab-replay data/12302019.NASDAQ_ITCH50 --stats --resting > data/replay-eod.txt

# 4. Compare counts (host)
diff -u data/python-counts.txt data/cpp-counts.txt
```

`--resting` prints `resting books=… nonempty=… orders=… shares=…`, then one
line per symbol with resting orders: trading state, bid/ask order and share
totals, best bid/ask, and whether the final book is crossed.

| Check | Evidence source | Status |
|---|---|---|
| Per-type message counts match an independent count | `diff` of steps 2 and 3 | Pending |
| Zero unknown-order errors | `unknown_orders=` in `--stats` | Pending |
| Crossed books during continuous trading | `crossed_updates=` and first-cross stderr line | Pending |
| End-of-day books empty or legitimately resting | `--resting` summary and per-symbol lines | Pending |
| External top-of-book / trade-print spot check | Trusted external source, if available | Optional |

Until these checks are run and their outcomes documented here, Milestone M1 is
not complete.
