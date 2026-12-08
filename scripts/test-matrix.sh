#!/usr/bin/env bash
# Run the engine tests under several build configs (idea from duckdb test/configs).
# Usage: scripts/test-matrix.sh       (about 2 minutes; the Makefile target is test-matrix)
# Each config builds the engine object with ENGINE flags and the tests with TEST flags.
# The tests keep their asserts in every config, so -DNDEBUG applies to the engine only.
set -uo pipefail
cd "$(dirname "$0")/.." || exit 2
work="$(mktemp -d)"
trap 'rm -r -- "$work"' EXIT
warn=(-std=c11 -Wall -Wextra -Werror -pedantic)
fail=0 ran=0

# run_config NAME CC "ENGINE FLAGS" "TEST FLAGS" LINK_FLAGS
run_config() {
  local name=$1 cc=$2 eflags=$3 tflags=$4 d="$work/$1"
  mkdir -p "$d"
  echo "== config $name ($cc, engine: $eflags, tests: $tflags)"
  # shellcheck disable=SC2086
  nice -n 15 "$cc" "${warn[@]}" $eflags -c engine/miltoast.c -o "$d/engine.o" || {
    echo "FAIL build engine [$name]"
    fail=1
    return
  }
  # shellcheck disable=SC2086
  nice -n 15 "$cc" "${warn[@]}" $eflags -c engine/oracle/ref.c -o "$d/ref.o" || {
    echo "FAIL build oracle [$name]"
    fail=1
    return
  }
  # test NAME SOURCE [EXTRA LINK FLAGS...]
  t() {
    local tn=$1 src=$2 t0=$SECONDS
    shift 2
    # shellcheck disable=SC2086
    nice -n 15 "$cc" "${warn[@]}" $tflags "$src" "$d/engine.o" "$@" -lm -pthread -o "$d/$tn" &&
      "$d/$tn" >"$d/$tn.log" 2>&1
    local rc=$?
    if [ $rc -ne 0 ]; then
      echo "FAIL $tn [$name] exit $rc"
      tail -5 "$d/$tn.log"
      fail=1
    else echo "ok   $tn [$name] $((SECONDS - t0))s"; fi
    ran=$((ran + 1))
  }
  t miltoast engine/test_miltoast.c
  t alloc engine/test_alloc.c -Wl,--wrap=malloc
  # The capacity test allocates 512 MB of vectors, which is slow under sanitizers.
  case "$eflags" in *-fsanitize*) echo "skip capacity [$name]: slow with sanitizers" ;; *) t capacity engine/test_capacity.c ;; esac
  t snapshot engine/test_snapshot.c
  t features engine/test_features.c -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc
  # The load test is too slow under sanitizers (over 4 minutes), so only unsanitized configs run it.
  case "$eflags" in *-fsanitize*) echo "skip load [$name]: too slow with sanitizers" ;; *NDEBUG*) echo "skip load [$name]: O2 already ran it" ;; *) t load engine/test_load.c ;; esac
  # fuzz_diff gets a short run. It includes stdio.h by flag, as the Makefile does.
  # shellcheck disable=SC2086
  nice -n 15 "$cc" "${warn[@]}" $tflags -include stdio.h -DMT_CHECK_BOUNDS engine/fuzz_diff.c "$d/engine.o" "$d/ref.o" -lm -pthread -o "$d/fuzz" &&
    "$d/fuzz" 20 1 >"$d/fuzz.log" 2>&1
  local rc=$?
  if [ $rc -ne 0 ]; then
    echo "FAIL fuzz_diff [$name] exit $rc"
    tail -5 "$d/fuzz.log"
    fail=1
  else echo "ok   fuzz_diff [$name]"; fi
  ran=$((ran + 1))
  # test_kernels includes the engine source, so it needs the TEST flags for its own build
  # (this keeps its asserts on). Skip it when the config puts NDEBUG in the engine flags only.
  # shellcheck disable=SC2086
  nice -n 15 "$cc" "${warn[@]}" $tflags engine/test_kernels.c -lm -pthread -o "$d/kernels" &&
    "$d/kernels" >"$d/kernels.log" 2>&1
  rc=$?
  if [ $rc -ne 0 ]; then
    echo "FAIL kernels [$name] exit $rc"
    tail -5 "$d/kernels.log"
    fail=1
  else echo "ok   kernels [$name]"; fi
  ran=$((ran + 1))
}

SAN="-g -fsanitize=address,undefined -fno-omit-frame-pointer"

# -O0 with ASan and UBSan: finds memory bugs and undefined behavior with no optimizer help.
run_config O0-asan-ubsan "${CC:-cc}" "-O0 $SAN" "-O0 $SAN"
# -O2: the release speed config. It finds bugs that only show with the optimizer on.
run_config O2 "${CC:-cc}" "-O2" "-O2"
# -O2 -DNDEBUG: the engine with asserts off. A side effect inside an assert would show here.
run_config O2-ndebug "${CC:-cc}" "-O2 -DNDEBUG" "-O2"

if command -v clang >/dev/null 2>&1; then
  # clang -O1 with ASan and UBSan: a second compiler finds different warnings and bugs.
  run_config clang-O1-asan-ubsan clang "-O1 $SAN" "-O1 $SAN"
else
  echo "== skip config clang-O1-asan-ubsan: clang not found"
fi

echo "test-matrix: $ran runs, $([ $fail -eq 0 ] && echo all ok || echo FAILURES)"
exit $fail
