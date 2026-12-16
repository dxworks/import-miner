#!/usr/bin/env bash
# Runs the import-miner binary for this machine. Usage: import-miner.sh <target> <output folder>
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
case "$(uname -m)" in aarch64|arm64) arch=arm64 ;; *) arch=amd64 ;; esac
os=linux
if [[ "$(uname -s)" == "Darwin" ]]; then
  os=darwin
  # A shell running under Rosetta reports x86_64 on an Apple Silicon Mac.
  if [[ "$(sysctl -n hw.optional.arm64 2>/dev/null || true)" == "1" ]]; then arch=arm64; fi
  # The macos-x64 package has only the Intel binary; Rosetta runs it on Apple Silicon.
  if [[ ! -f "$here/import-miner-darwin-$arch" ]]; then arch=amd64; fi
fi
bin="$here/import-miner-$os-$arch"
[[ -f "$bin" ]] || { echo "import-miner: $bin is missing" >&2; exit 1; }

# Some unzip tools drop the executable bit; macOS quarantines browser downloads.
[[ -x "$bin" ]] || chmod +x "$bin"
if [[ "$os" == "darwin" ]]; then xattr -d com.apple.quarantine "$bin" 2>/dev/null || true; fi
exec "$bin" "$@"
