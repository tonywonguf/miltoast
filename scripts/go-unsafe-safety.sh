#!/usr/bin/env bash
# Require a "// SAFETY:" comment for each use of package unsafe (idea from the
# TypeScript customlint unsafesafety rule).
# The comment goes on the same line or in the comment block right above the line.
# Usage: scripts/go-unsafe-safety.sh [DIR]   Set UNSAFE_REPORT=1 to print hits and exit 0.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
dir="${1:-$root/cmd}"

hits=0 total=0
while IFS= read -r file; do
  mapfile -t lines <"$file"
  for i in "${!lines[@]}"; do
    line="${lines[$i]}"
    [[ "$line" =~ unsafe\. ]] || continue
    [[ "$line" =~ ^[[:space:]]*// ]] && continue
    total=$((total + 1))
    ok=0
    [[ "$line" == *"// SAFETY:"* ]] && ok=1
    # Walk up through the comment block that ends right above this line.
    j=$((i - 1))
    while [ $ok -eq 0 ] && [ $j -ge 0 ] && [[ "${lines[$j]}" =~ ^[[:space:]]*// ]]; do
      [[ "${lines[$j]}" == *"// SAFETY:"* ]] && ok=1
      j=$((j - 1))
    done
    if [ $ok -eq 0 ]; then
      echo "${file#"$root"/}:$((i + 1)): unsafe use without a // SAFETY: comment"
      hits=$((hits + 1))
    fi
  done
done < <(rg -l 'unsafe\.' -g '*.go' -g '!*_test.go' "$dir")

echo "go-unsafe-safety: $hits of $total unsafe uses lack a SAFETY comment"
if [ "$hits" -gt 0 ]; then
  if [ "${UNSAFE_REPORT:-0}" = 1 ]; then
    echo "(report only mode: exit 0)"
    exit 0
  fi
  exit 1
fi
