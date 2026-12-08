#!/usr/bin/env bash
# Generate the small seed corpus tests/fuzz-corpus/diff/ in a deterministic way.
# Usage: scripts/gen-fuzz-corpus.sh [OUT_DIR]
# File naming rule: NN-SHORT-WORD.bin (the number keeps the replay order stable).
# The same script always writes the same bytes (a fixed LCG, no clock, no /dev/urandom).
set -euo pipefail
out="${1:-$(dirname "$0")/../tests/fuzz-corpus/diff}"
mkdir -p "$out"

# gen NAME LENGTH SEED MODE   (MODE: rand, zero, ff, ramp)
gen() {
  local name=$1 len=$2 state=$3 mode=$4 hex="" i b
  for ((i = 0; i < len; i++)); do
    state=$(((state * 6364136223846793005 + 1442695040888963407) & 0x7fffffffffffffff))
    case $mode in
      rand) b=$(((state >> 33) & 255)) ;;
      zero) b=0 ;;
      ff) b=255 ;;
      ramp) b=$((i & 255)) ;;
    esac
    hex+=$(printf '%02x' "$b")
  done
  printf '%s' "$hex" | xxd -r -p >"$out/$name"
}

gen 01-empty.bin 0 1 zero
gen 02-zeros.bin 256 2 zero
gen 03-ones.bin 256 3 ff
gen 04-ramp.bin 512 4 ramp
gen 05-rand-small.bin 128 5 rand
gen 06-rand-mid.bin 1024 6 rand
gen 07-rand-large.bin 4096 7 rand
gen 08-rand-other.bin 2048 8 rand
