#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
binary="${1:-$root/build/release/lob_harness}"
valgrind --tool=cachegrind --cachegrind-out-file="$root/cachegrind.out" "$binary" 1000000
cg_annotate "$root/cachegrind.out" | head -80
