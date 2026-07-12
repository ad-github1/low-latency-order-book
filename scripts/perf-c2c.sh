#!/usr/bin/env bash
set -euo pipefail
echo "perf c2c is reserved for the threaded stretch target; the current engine is single-threaded."
echo "Future invocation: perf c2c record -g -- ./build/release/lob_harness; perf c2c report"
