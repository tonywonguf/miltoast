#!/usr/bin/env bash
# shellcheck disable=SC2034 # fake, values and commands are read through the nameref in pick()
# Random command line fuzz from the help output (idea from curl randcurl.pl).
# Builds the miltoast Go binary, reads its flags from -h, and runs random command lines.
# Each run uses timeout 5, a temp dir as cwd and HOME, and random stdin commands.
# A run fails on "panic:" or "goroutine " in its output, exit code 2 with a trace, or a timeout.
# Usage: scripts/cli-fuzz.sh [-s SEED] [-t SECONDS] [-n MAX_RUNS]
#   Default: seed 1, 60 seconds. The same seed gives the same command lines.
set -uo pipefail
seed=1 seconds=60 max_runs=1000000
while getopts "s:t:n:" opt; do
  case $opt in
    s) seed=$OPTARG ;;
    t) seconds=$OPTARG ;;
    n) max_runs=$OPTARG ;;
    *)
      echo "usage: $0 [-s SEED] [-t SECONDS] [-n MAX_RUNS]"
      exit 2
      ;;
  esac
done
root="$(cd "$(dirname "$0")/.." && pwd)"
work="$(mktemp -d)"
trap 'rm -r -- "$work"' EXIT

(cd "$root" && CGO_ENABLED=1 nice -n 15 go build -o "$work/miltoast" ./cmd/miltoast) || {
  echo "build failed"
  exit 1
}

# Flags from the usage line of the -h output (any "-name" or "--name" word).
flags=()
while IFS= read -r f; do flags+=("$f"); done < <("$work/miltoast" -h 2>&1 </dev/null | rg -o -- "--?[A-Za-z][A-Za-z0-9_-]*" | sed -E "s/^-+//" | rg -v "^(help|h)$" | sort -u)
[ ${#flags[@]} -gt 0 ] || {
  echo "no flags found in -h output"
  exit 1
}
echo "cli-fuzz: seed $seed, flags: ${flags[*]}"

RANDOM=$seed
fake=(nope verbose x config port listen help h v)
values=("" "x" "db.journal" "../escape.journal" "/" "." "-" "--" "a b" "$(printf 'a%.0s' {1..300})" "0" "-1" "99999999999")
commands=("help" "create a 2 l2" "insert a k 1 2" "search a 1 1 2" "get a k" "delete a k" "exit" "bogus" "create a 0 l2")

pick() {
  local -n arr=$1
  printf '%s' "${arr[$((RANDOM % ${#arr[@]}))]}"
}

runs=0 bad=0 start=$SECONDS
while [ $((SECONDS - start)) -lt "$seconds" ] && [ $runs -lt "$max_runs" ]; do
  runs=$((runs + 1))
  args=()
  n=$((RANDOM % 4))
  for ((k = 0; k < n; k++)); do
    case $((RANDOM % 4)) in
      0) args+=("-$(pick flags)" "$(pick values)") ;;
      1) args+=("--$(pick flags)=$(pick values)") ;;
      2) args+=("-$(pick fake)" "$(pick values)") ;;
      3) args+=("$(pick values)") ;;
    esac
  done
  input=""
  for ((k = 0; k < RANDOM % 6; k++)); do input+="$(pick commands)"$'\n'; done
  run_dir="$work/run$runs"
  mkdir "$run_dir"
  out="$run_dir/out.txt"
  # HOME and cwd are the run folder. The binary only writes where --db points, relative to cwd.
  # Absolute --db values such as "/" fail on open (a directory, not a regular file).
  (cd "$run_dir" && printf '%s' "$input" | HOME="$run_dir" timeout 5 "$work/miltoast" "${args[@]}" >"$out" 2>&1)
  rc=$?
  if [ $rc -eq 124 ]; then
    # Reading stdin ends at EOF, so a run that hangs is a bug.
    echo "HANG (run $runs): miltoast ${args[*]}"
    bad=$((bad + 1))
  elif rg -q 'panic:|^goroutine [0-9]+ ' "$out"; then
    echo "PANIC (run $runs, exit $rc): miltoast ${args[*]}"
    head -5 "$out"
    bad=$((bad + 1))
  fi
  rm -r -- "$run_dir"
done
echo "cli-fuzz: $runs runs, $bad failures (seed $seed)"
[ $bad -eq 0 ]
