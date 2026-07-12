# Deep-review closure ledger

| Finding | Status | Evidence |
|---|---|---|
| Linear best recovery caused an O(range) tail | Fixed | Hierarchical bitmap plus retained linear A/B; 199,999-gap p99.9 fell from 542 µs to one 42 ns clock quantum locally |
| Cancel histogram mixed misses and successful unlinks | Fixed | Exact live-ID tracking and separate `cancel_success`/`cancel_rejected` HdrHistograms |
| Per-cancel pause/resume dominated measurements | Fixed | Refill boundary amortized across 4,096 operations |
| Crossing-modify result contract undocumented | Fixed | README contract and full/partial/non-crossing tests |
| ITCH parser/replay absent | Fixed | Streaming `A/F/E/C/X/D/U/S`, extractor, auto-sized replay, binary fixtures |
| Signed 32-bit price silently overflowed high `price4` | Fixed | `Price=int64_t`; max-`uint32_t` parser and sparse replay tests |
| ITCH flat replay could allocate hundreds of MB/GB | Fixed | Auto flat/sparse selection with configurable two-million-level threshold |
| Replay failed on any counted anomaly | Fixed | Tolerant default, `--strict` opt-in, malformed input remains fatal |
| Rejected reductions polluted success counters | Fixed | Attempted/applied counters separated and tested |
| Locked quote policy implicit | Fixed | Equal opposing price deliberately rejected before mutation and counted separately |
| Release/benchmark CI regression | Fixed | Debug/Release test matrix and compile-only benchmark/replay/recovery job |
| Wide bitmap path weakly protected | Fixed | 200K-operation bid/sell ground-truth attack in the regular test suite |
| Parser fuzzing absent | Fixed in CI | Raw and framed libFuzzer target; Ubuntu Clang CI runs 20K smoke cases |
| STP absent | Fixed | Owner IDs plus Allow/CancelAggressor/CancelResting/DecrementBoth policies and tests |
| STP prevention was opaque when residual rested | Fixed | Dedicated prevention callback reports action, IDs, owner, price, and affected quantity |
| Snapshot/recovery absent | Fixed | Versioned deterministic flat/sparse save/load and restore CLI |
| Sequence/gap semantics absent | Fixed at boundary | Transport-level tracker detects gap/old/duplicate; ITCH tracking number is not misused |
| SPSC design only prose | Fixed as primitive | Bounded release/acquire queue, false-sharing separation, ordered test, local TSan pass |
| Memory-per-instrument analysis absent | Fixed | README quantifies levels, enlarged owner-aware pool, index, and auto fallback |
| Real retained data absent | Fixed for a subset | Official 2019 AAPL fixture with SHA-256, clean replay, derivation record |
| Snapshot/determinism equivalence unproven | Fixed | Real fixture proves repeated byte identity, midpoint resume, execution-stream equality, and flat/sparse FIFO equality |
| Live transport integration absent | Fixed in code | MoldUDP64 multicast receiver journals before parse/apply, recovers gaps and overlaps exactly once, and dispatches into bounded single-owner book shards |
| Durable log/resume absent | Fixed | CRC32C monotonic WAL, sequence-bearing snapshots, journal replay, and midpoint recovery equivalence |
| Multi-instrument dispatcher absent | Fixed | Single-owner sparse shards, bounded SPSC ingress, backpressure/error metrics, TSan coverage |
| Full-day retained/reconciled run | Automated, environment-bound | Checksum/gzip verification, strict replay, resource report, snapshot restore, and manual CI workflow are ready; the multi-gigabyte external run is not fabricated locally |
| Pinned-core Linux latency evidence | Automated, environment-bound | Five pinned trials, system/governor provenance, A/B output, and artifact workflow are ready; macOS numbers remain labelled sanity checks |
| Venue retransmission deployment | External | Protocol/client hooks exist; endpoint, credentials, multicast routes, and alerting require venue/network environment |

## Reproduction

```bash
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure

cmake --preset release
cmake --build --preset release
ctest --test-dir build/release --output-on-failure

./build/release/lob_itch_replay samples/01302019.AAPL.ITCH50.subset AAPL \
  --snapshot aapl.snapshot
./build/release/lob_snapshot_restore aapl.snapshot
./build/release/lob_gap_bench
./build/release/lob_bench --benchmark_filter='BM_Cancel|BM_AdjacentBestRecovery|BM_MatchTop'
```

The frozen `LinearTickBook` exists only for before/after evidence. Application order entry uses bitmap `TickBook`; wide ITCH reconstruction automatically selects `MapBook`.
