#!/usr/bin/env bash
# Cut one import-miner-voyager-<platform>.zip per Voyager platform from the all-platform zip:
# the same files, with only that platform's binary.
# Usage: scripts/split-platforms.sh <import-miner-voyager.zip> <output folder>
set -euo pipefail

zip="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
mkdir -p "$2"; out="$(cd "$2" && pwd)"
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT

# <voyager platform> <binary in bin/>
while read -r platform binary; do
  rm -rf "$work/import-miner"
  unzip -q "$zip" -d "$work"
  bin="$work/import-miner/bin"
  [[ -f "$bin/$binary" ]] || { echo "$binary is not in $zip" >&2; exit 1; }
  find "$bin" -type f -name 'import-miner-*' ! -name "$binary" -delete
  rm -f "$out/import-miner-voyager-$platform.zip"
  (cd "$work" && zip -qr -X "$out/import-miner-voyager-$platform.zip" import-miner)
  echo "import-miner-voyager-$platform.zip: $binary"
done <<'PLATFORMS'
win-x64 import-miner-windows-amd64.exe
linux-x64 import-miner-linux-amd64
linux-arm64 import-miner-linux-arm64
macos-x64 import-miner-darwin-amd64
macos-arm64 import-miner-darwin-arm64
PLATFORMS
