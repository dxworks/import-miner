#!/usr/bin/env bash
# Pack the Voyager instrument from the binaries in build/dist (run `make dist` first).
# Usage: scripts/package.sh [version]   -> build/import-miner-voyager.zip
set -euo pipefail

version="${1:-0.0.0-dev}"
root="$(cd "$(dirname "$0")/.." && pwd)"
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
stage="$work/import-miner"
mkdir -p "$stage/bin" "$stage/results" "$stage/licenses"

for p in darwin-arm64 darwin-amd64 linux-arm64 linux-amd64 windows-amd64.exe; do
  cp "$root/build/dist/import-miner-$p" "$stage/bin/"
done
cp "$root/bin/import-miner.sh" "$stage/bin/"
chmod +x "$stage"/bin/*
cp "$root/README.md" "$root/LICENSE" "$root/instrument.yml" "$stage/"
awk -v v="$version" '{print} /^id:/ {print "version: " v}' "$root/instrument.v2.yml" > "$stage/instrument.v2.yml"
cp "$root/vendor/LICENSE-codebase-memory-mcp" "$stage/licenses/codebase-memory-mcp"
cp "$root/vendor/tree-sitter/LICENSE" "$stage/licenses/tree-sitter"
for g in "$root"/vendor/grammars/*/; do cp "$g/LICENSE" "$stage/licenses/tree-sitter-$(basename "$g")"; done

rm -f "$root/build/import-miner-voyager.zip"
(cd "$work" && zip -qr -X "$root/build/import-miner-voyager.zip" import-miner)
echo "$(du -h "$root/build/import-miner-voyager.zip" | cut -f1) build/import-miner-voyager.zip ($version)"
