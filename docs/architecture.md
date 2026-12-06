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
    ORDERBOOK --> BENCHTEST
    UNIT --> BOOK
```

Key implementation properties:

- `ReferenceBook` is the simple correctness oracle.
- `OrderBook` provides the allocation-free implementation.
- `ObjectPool` owns 32-byte order records and an intrusive free list.
- `OpenAddressingIndex` maps order IDs to pool indices.
- `PriceLadder` combines dense slots with a sparse map fallback.
- `LevelBitmap` provides O(1) hierarchical best-level discovery.
- The differential harness applies seeded operations to both implementations
  and compares errors, top-of-book, and complete canonical dumps.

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
