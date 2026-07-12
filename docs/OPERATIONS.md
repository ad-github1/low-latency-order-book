# Production operations runbook

## Build artifacts

Use the Release preset for deployment and the Profile preset for investigation. Preserve the compiler version and binary checksum with every deployment. Run Debug ASan/UBSan, Release tests, TSan concurrency tests, and the parser-fuzz CI job before promotion.

## Live startup

1. Verify multicast route, receive-buffer sizing, interface affinity, and retransmission endpoint reachability.
2. Restore the latest per-instrument snapshots and note their `last_sequence` values.
3. Replay the durable journal after each snapshot sequence.
4. Start MoldUDP64 capture at the next expected sequence.
5. Only mark the service ready after live sequence continuity and book invariants are confirmed.

Example capture (fsync every record):

```bash
lob_mold_capture 233.54.12.1 18000 /var/lib/lob/live.wal \
  10.20.0.15 0 10.20.0.20 19000 1 65536 16777216
```

The last two values are per-instrument order capacity and requested UDP receive-buffer bytes. Confirm the effective receive-buffer value against host `rmem_max`; kernels may cap it.

## Gap policy

- Do not advance book state across a sequence gap.
- Emit a retransmission request for the missing range.
- Continue accepting retransmitted overlap; already-applied messages are suppressed.
- Alert if the gap exceeds the retransmission limit or recovery deadline.
- Keep one journal per Mold session. If the session changes, capture stops before applying the first new-session packet; rotate the journal, recover the new session from its authoritative start/retransmission source, and reconcile against a fresh snapshot before readiness.

## Journal and snapshots

- The journal is written before ITCH decoding/application.
- Default fsync interval `1` prioritizes durability. Increasing it explicitly accepts loss of the last batch after host failure.
- CRC or monotonic-sequence failure is fatal for automatic replay; quarantine the file and recover from the last verified snapshot/source.
- Snapshot restore is all-or-discard: never expose a partially restored engine after an error.
- Snapshot FIFO order within `(side, price)` is contractual.

## Backpressure

`ShardedMarket::submit` returns false when a shard queue is full; `submit_blocking` waits while the service is running. Production callers must choose and monitor a policy: block upstream, spill to a durable queue, or fail readiness. Silent drops are forbidden. Track submitted, processed, backpressure, unknown-instrument, and worker-error counters.

## Shutdown

1. Stop ingress and retransmission requests.
2. Drain shard queues.
3. Persist sequence-bearing snapshots.
4. Durably flush the journal.
5. Record final sequence, counters, binary version, and snapshot checksums.

## Alerts

Page on malformed Mold packets, CRC failure, non-monotonic WAL, unrecovered gaps, worker errors, queue saturation, capacity rejection, locked/crossed feed updates, snapshot failure, or sequence divergence. Laptop benchmark numbers are never used as production SLOs.

## Disaster recovery drill

Regularly prove: full journal replay equals snapshot plus remaining journal; repeated replay is byte deterministic; flat and sparse canonical states reconcile; and a deliberately injected gap is recovered exactly once. These properties are part of the automated test suite, but deployment storage/network drills remain mandatory.
