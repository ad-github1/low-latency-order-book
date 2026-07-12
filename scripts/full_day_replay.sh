#!/usr/bin/env bash
set -euo pipefail
if [[ $# -lt 3 ]]; then
  echo "usage: $0 <official-itch50.gz-url> <stock> <output-directory>" >&2
  exit 1
fi
url="$1"
stock="$2"
output="$3"
root="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$output"
source_file="$output/$(basename "$url")"
fixture="$output/$(basename "${url%.gz}").${stock}.itch"
echo "utc_start=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "source_url=$url"
curl -L --fail --retry 5 --continue-at - "$url" -o "$source_file"
curl -L --fail --retry 5 "$url.md5sum" -o "$output/source.md5sum"
expected_md5="$(awk 'NR == 1 { print $1 }' "$output/source.md5sum")"
if command -v md5sum >/dev/null 2>&1; then
  actual_md5="$(md5sum "$source_file" | awk '{ print $1 }')"
else
  actual_md5="$(md5 -q "$source_file")"
fi
if [[ "$actual_md5" != "$expected_md5" ]]; then
  echo "source MD5 mismatch: expected=$expected_md5 actual=$actual_md5" >&2
  exit 2
fi
echo "source_md5=$actual_md5"
gzip -t "$source_file"
if command -v sha256sum >/dev/null 2>&1; then
  sha256sum "$source_file" | tee "$source_file.sha256"
else
  shasum -a 256 "$source_file" | tee "$source_file.sha256"
fi
gzip -dc "$source_file" | \
  "$root/build/release/lob_itch_extract" "$stock" "$fixture" 18446744073709551615
if command -v sha256sum >/dev/null 2>&1; then
  sha256sum "$fixture" | tee "$fixture.sha256"
else
  shasum -a 256 "$fixture" | tee "$fixture.sha256"
fi
if [[ "$(uname -s)" == "Linux" && -x /usr/bin/time ]]; then
  /usr/bin/time -v -o "$fixture.resources.txt" \
    "$root/scripts/replay_sample.sh" "$fixture" "$stock" \
    --strict --snapshot "$fixture.snapshot" | tee "$fixture.replay.txt"
else
  /usr/bin/time -l "$root/scripts/replay_sample.sh" "$fixture" "$stock" \
    --strict --snapshot "$fixture.snapshot" 2>"$fixture.resources.txt" | \
    tee "$fixture.replay.txt"
fi
"$root/build/release/lob_snapshot_restore" "$fixture.snapshot" | \
  tee "$fixture.snapshot-restore.txt"
echo "utc_end=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
