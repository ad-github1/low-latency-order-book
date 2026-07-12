#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
binary="${1:-$root/build/release/lob_harness}"
messages="${2:-5000000}"
perf stat -d "$binary" "$messages"
perf record -g --call-graph dwarf -o "$root/perf.data" "$binary" "$messages"
