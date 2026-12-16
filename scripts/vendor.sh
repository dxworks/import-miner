#!/usr/bin/env bash
# Refresh vendor/ from a codebase-memory-mcp clone: the tree-sitter runtime and only the grammars we use.
# Usage: scripts/vendor.sh <codebase-memory-mcp-clone> [commit]   (default: the commit in vendor/CBM_COMMIT)
set -euo pipefail

GRAMMARS="c c_sharp cpp go java javascript kotlin php python ruby rust scala tsx typescript"

clone="${1:?path of a codebase-memory-mcp clone required}"
root="$(cd "$(dirname "$0")/.." && pwd)"
commit="$(git -C "$clone" rev-parse "${2:-$(cat "$root/vendor/CBM_COMMIT")}^{commit}")"
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT

paths=(LICENSE internal/cbm/vendored/ts_runtime)
for g in $GRAMMARS; do paths+=("internal/cbm/vendored/grammars/$g"); done
# Read from the commit, not from the working tree, so local edits in the clone never get in.
git -C "$clone" archive "$commit" "${paths[@]}" | tar x -C "$work"

rm -rf "$root/vendor"; mkdir -p "$root/vendor"
mv "$work/LICENSE" "$root/vendor/LICENSE-codebase-memory-mcp"
mv "$work/internal/cbm/vendored/ts_runtime" "$root/vendor/tree-sitter"
mv "$work/internal/cbm/vendored/grammars" "$root/vendor/grammars"
echo "$commit" > "$root/vendor/CBM_COMMIT"
echo "vendored $(echo $GRAMMARS | wc -w | tr -d ' ') grammars from $commit: $(du -sh "$root/vendor" | cut -f1)"
