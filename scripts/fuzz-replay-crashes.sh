#!/usr/bin/env bash
# Replay every file of a crash folder against the diff fuzz harness.
# Usage: scripts/fuzz-replay-crashes.sh CRASH_DIR
# Exit 0 if no input crashes. Exit 1 if any input still crashes or the folder has no files.
set -uo pipefail
dir="${1:?usage: fuzz-replay-crashes.sh CRASH_DIR}"
root="$(cd "$(dirname "$0")/.." && pwd)"
cc="${CC:-cc}"
bin="$(mktemp -d)/replay"

nice -n 15 "$cc" -std=c11 -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
  -DMT_LIBFUZZER -DMT_CHECK_BOUNDS -include stdio.h \
  "$root/engine/miltoast.c" "$root/engine/oracle/ref.c" "$root/engine/fuzz_diff.c" \
  "$root/engine/testlib/corpus_replay.c" -lm -pthread -o "$bin" || {
  echo "build failed"
  exit 1
}

count=0 bad=0
shopt -s nullglob
for f in "$dir"/*; do
  [ -f "$f" ] || continue
  count=$((count + 1))
  # corpus_replay takes a folder, so give it one file in a private temp folder.
  one="$(mktemp -d)"
  cp -- "$f" "$one/input"
  if ! timeout 60 "$bin" "$one" >/dev/null 2>&1; then
    echo "STILL CRASHES: $f"
    bad=$((bad + 1))
  fi
  rm -f -- "$one/input"
  rmdir -- "$one"
done
if [ "$count" -eq 0 ]; then
  echo "no files in $dir"
  exit 1
fi
echo "replayed $count inputs, $bad still crash"
[ "$bad" -eq 0 ]
