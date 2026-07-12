#!/usr/bin/env bash
set -euo pipefail
if [[ "$(uname -s)" != "Linux" ]]; then
  echo "This provenance harness requires Linux for taskset/perf semantics." >&2
  exit 1
fi
root="$(cd "$(dirname "$0")/.." && pwd)"
allowed="$(taskset -pc $$ | awk -F': ' '{ print $2 }')"
first_allowed="${allowed%%,*}"
first_allowed="${first_allowed%%-*}"
core="${1:-$first_allowed}"
messages="${2:-5000000}"
echo "utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "system=$(uname -a)"
echo "compiler=$(c++ --version | head -1)"
lscpu | sed -n '1,25p'
governor="/sys/devices/system/cpu/cpu${core}/cpufreq/scaling_governor"
if [[ -r "$governor" ]]; then echo "governor=$(<"$governor")"; fi
echo "core=$core messages=$messages"
for trial in 1 2 3 4 5; do
  echo "trial=$trial"
  taskset -c "$core" "$root/build/release/lob_harness" "$messages"
done
taskset -c "$core" "$root/build/release/lob_bench" --benchmark_min_time=1s
