#!/usr/bin/env bash
set -euo pipefail
if [[ $# -lt 2 ]]; then
  echo "usage: $0 <decompressed-itch-file> <stock> [replay-options...]" >&2
  exit 1
fi
root="$(cd "$(dirname "$0")/.." && pwd)"
file="$1"
stock="$2"
shift 2
if command -v sha256sum >/dev/null 2>&1; then
  checksum="$(sha256sum "$file" | awk '{print $1}')"
else
  checksum="$(shasum -a 256 "$file" | awk '{print $1}')"
fi
echo "utc=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "file=$file"
echo "sha256=$checksum"
echo "stock=$stock"
echo "system=$(uname -a)"
echo "compiler=$(c++ --version | head -1)"
"$root/build/release/lob_itch_replay" "$file" "$stock" "$@"
