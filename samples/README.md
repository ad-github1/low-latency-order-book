# Retained real-data fixture

`01302019.AAPL.ITCH50.subset` contains complete, length-prefixed AAPL records extracted without re-encoding from NASDAQ's official `01302019.NASDAQ_ITCH50.gz` file.

- Official source: [NASDAQ `01302019.NASDAQ_ITCH50.gz`](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/01302019.NASDAQ_ITCH50.gz)
- Source trading date: 2019-01-30
- Stock locate: 14
- Retained messages: 303
- Fixture SHA-256: `d51d2166a08b2fe6019f2d2654c9a0d339dee4801cce33dc1af7f3d300e0bd73`
- Fixture size: 10,252 bytes

The full official file is 4.76 GB compressed, so the repository retains a small stock-filtered subset. It was derived from the first 4,067,328 compressed bytes; the compressed stream is intentionally truncated, but `lob_itch_extract` writes only complete ITCH records. The resulting fixture parses with zero malformed records.

```bash
curl -L -r 0-4067327 \
  'https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/01302019.NASDAQ_ITCH50.gz' \
  -o first-part.gz
gzip -dc first-part.gz 2>/dev/null | \
  ./build/release/lob_itch_extract AAPL extracted.itch 10000 --allow-truncated-input
shasum -a 256 extracted.itch
./build/release/lob_itch_replay extracted.itch AAPL --snapshot aapl.snapshot
```

Observed local replay result (Apple Silicon, non-isolated macOS): 303 parsed, 178 adds, 57 executions, 1 partial cancel, 60 deletes, 7 unsupported/ignored messages, 101 final resting orders, zero malformed records, zero rejected updates, and approximately 2.87M feed messages/sec in the latest run. This is parser/replay evidence, not a latency benchmark or a full-day validation claim.
