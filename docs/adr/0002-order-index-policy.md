# ADR 0002: Default order-index policy

- Status: accepted
- Date: 2026-12-14

## Context

`OrderBook` is templated on how it maps an `OrderId` to a pool index. Phase 2
built two policies:

- `OpenAddressingIndex`: power-of-two table, linear probing, splitmix64 hash,
  backward-shift deletion, sized at 2x the live-order capacity.
- `PagedDirectIndex`: `id / 256` is looked up in an open-addressing page
  directory that points into a preallocated, lazily committed page arena.
  Empty pages are reclaimed. This design targets ITCH's roughly increasing
  order reference numbers.

Both pass the 10⁸-operation differential soak under ASan and UBSan, and both
make zero allocations after construction.

## Measurements

Median CPU time, 5 repetitions. See `docs/optimization-journal.md` for the setup.

| Benchmark | Open addressing | Paged direct |
|---|---:|---:|
| Add, batch of 256 | 22,403 ns | 26,122 ns |
| Cancel | 14.4 ns | 15.4 ns |
| Execute | 14.0 ns | 15.5 ns |
| Replace | 68.0 ns | 99.2 ns |
| Mixed iteration | 37.2 ns | 51.2 ns |

## Decision

`OpenAddressingIndex` remains the default (`OrderBook<>`). It is faster on
every mutating operation, ~27% faster on the mixed workload, and uses less
memory: 2 slots per order versus up to one 1 KiB page per order in the worst
case.

`PagedDirectIndex` is kept as an alternative policy because its locality
assumption has not been tested on real ITCH ids. The synthetic benchmark ids
do not have the dense, increasing pattern of a real feed. Revisit this decision
in Phase 4 using an actual NASDAQ capture.

## Consequences

- Both policies stay in the differential test and the allocation test, so
  neither one bit-rots.
