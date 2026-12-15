# MicrostructureLab Architecture

The diagram separates components that exist in the repository today from the target
pipeline described in [implementation.md](../implementation.md).

## Current architecture

```mermaid
flowchart LR
    subgraph BUILD["Build and dependencies"]
        CMAKE["CMake + CMakePresets"]
        GTEST["GoogleTest"]
        BENCH["Google Benchmark"]
    end

    subgraph CORE["Core data model"]
        TYPES["core/types.hpp"]
        ASSERT["core/assert.hpp"]
        PLATFORM["core/platform.hpp"]
    end

    subgraph BOOK["L3 order book"]
        REF["ReferenceBook"]
        POOL["ObjectPool"]
        INDEX["Open-addressing / paged index"]
        LADDER["Dense + sparse PriceLadder"]
        BITMAP["64-ary LevelBitmap"]
        ORDERBOOK["Templated OrderBook"]
        REF -->|"oracle semantics"| ORDERBOOK
        POOL --> ORDERBOOK
        INDEX --> ORDERBOOK
        LADDER --> ORDERBOOK
        BITMAP --> LADDER
    end

    subgraph MATCHING["Matching"]
        MATCHTYPES["OrderRequest / TIF"]
        ENGINE["MatchingEngine<Book>"]
        REPORTS["Caller-owned execution reports"]
        ORDERBOOK --> ENGINE
        REF --> ENGINE
        MATCHTYPES --> ENGINE --> REPORTS
    end

    subgraph FEED["ITCH feed (in progress)"]
        FRAME["2-byte length-prefixed messages"]
        PARSER["Bounds-checked ITCH 5.0 parser"]
        REPLAY["ItchToBook: per-locate books and trade prints"]
        FRAME --> PARSER --> REPLAY
    end

    subgraph VERIFY["Validation"]
        UNIT["Unit and primitive tests"]
        DIFF["Seeded differential tests"]
        BENCHTEST["Google Benchmarks"]
    end

    CMAKE --> TYPES
    CMAKE --> CORE
    CMAKE --> BOOK
    GTEST --> UNIT
    BENCH --> BENCHTEST
    REF --> DIFF
    ORDERBOOK --> DIFF
    ENGINE --> DIFF
    PARSER --> UNIT
    ORDERBOOK --> BENCHTEST
    UNIT --> BOOK
```

Key implementation properties:

- `ReferenceBook` is the simple correctness oracle.
- `OrderBook` reserves all storage at construction (order pool, index, dense
  ladder, and `capacity + 1` sparse levels per side) and performs no heap
  allocation in `add`, `cancel`, `execute`, `replace`, `remove`, or top-of-book
  queries. Allocation regression tests cover dense levels, recentering, sparse
  levels, and IDs that open new paged-index pages. Cold queries (`dump`,
  `depth`) return allocating containers by design.
- `ObjectPool` owns 32-byte order records and an intrusive free list.
- `OpenAddressingIndex` maps order IDs to pool indices.
- `PagedDirectIndex` maps `id / 256` through a fixed open-addressing page
  directory into a preallocated, lazily committed page arena; pages return to a
  free list once their last ID is erased.
- `PriceLadder` combines dense slots with a fixed-capacity sorted sparse
  fallback whose level storage is pointer-stable.
- `LevelBitmap` provides hierarchical best-level discovery; the ladder caches
  the lowest and highest occupied prices. A separate presence bitmap lets the
  ladder shift existing levels in place when recentering.
- The differential harness applies seeded operations to both implementations
  and compares errors, top-of-book, and complete canonical dumps.
- `MatchingEngine<Book>` supports limit and market orders, GTC/Day/IOC/FOK,
  post-only limits, cancel, and modify. It uses the best FIFO maker order and
  reports fills at the maker's price. Reports are written to a caller-provided
  span; a short span rejects the request before changing book state.
- Matching operations on `OrderBook` use preallocated book storage and the
  report span; the reference implementation allocates by design. The reference
  matcher shares the matching algorithm and uses `ReferenceBook` as its book
  oracle.

## Target end-to-end pipeline

```mermaid
flowchart LR
    subgraph INGEST["Ingest"]
        ITCH["ITCH 5.0 file or MoldUDP64 multicast"]
        PARSER["Zero-copy ITCH parser"]
        ITCH --> PARSER
    end

    subgraph ENGINE["Native engine"]
        RING1["Lock-free SPSC ring"]
        SHARDS["Per-symbol L3 book shards"]
        MATCH["Matching engine"]
        HASH["Zobrist state hash"]
        PARSER --> RING1 --> SHARDS
        MATCH --> SHARDS
        SHARDS --> HASH
    end

    subgraph DERIVED["Derived state"]
        RING2["Lock-free SPSC ring"]
        ANALYTICS["OFI, micro-price, VPIN"]
        SIM["Execution simulator"]
        TIME["Snapshots and time index"]
        SHARDS --> RING2 --> ANALYTICS
        SHARDS --> SIM
        SHARDS --> TIME
    end

    subgraph DELIVERY["Presentation and research"]
        WEB["WebAssembly order-book time machine"]
        PY["nanobind and Python notebooks"]
        ANALYTICS --> WEB
        SIM --> WEB
        TIME --> WEB
        ANALYTICS --> PY
    end
```

Thread ownership remains single-writer: the feed thread parses and routes messages,
one shard thread owns each symbol's book, and downstream threads consume published
deltas. State transitions use feed timestamps rather than wall-clock time.
