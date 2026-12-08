#!/usr/bin/env bash
# Banned C function lint (idea from curl checksrc).
# Fails on unsafe C library calls in engine/*.c and engine/*.h.
# Suppress one line with a same-line comment: /* banned-ok: REASON */ (a reason is required).
# Usage: scripts/c-banned.sh [FILE...]      Set LINT_C_REPORT=1 to print hits and exit 0.
set -uo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root" || exit 2

# function:replacement
banned=(
  "strcpy:snprintf or memcpy with a checked length"
  "strcat:snprintf or memcpy with a checked length"
  "sprintf:snprintf"
  "vsprintf:vsnprintf"
  "gets:fgets"
  "atoi:strtol with an error check"
  "atol:strtol with an error check"
  "atof:strtod with an error check"
  "strtok:strtok_r or manual parsing"
)

if [ "$#" -gt 0 ]; then files=("$@"); else files=(engine/*.c engine/*.h); fi

hits=0 bad_reason=0
for entry in "${banned[@]}"; do
  fn="${entry%%:*}" fix="${entry#*:}"
  # A banned name is a whole word followed by "(" . Names such as snprintf do not match.
  while IFS= read -r line; do
    [ -n "$line" ] || continue
    file="${line%%:*}"
    rest="${line#*:}"
    num="${rest%%:*}"
    text="${rest#*:}"
    if [[ "$text" =~ banned-ok:[[:space:]]*([^[:space:]*][^*]*) ]]; then
      continue
    fi
    if [[ "$text" == *banned-ok* ]]; then
      echo "$file:$num: banned-ok needs a reason: /* banned-ok: REASON */"
      bad_reason=$((bad_reason + 1))
      continue
    fi
    echo "$file:$num: banned function $fn(): use $fix"
    hits=$((hits + 1))
  done < <(rg -n -H --no-heading "\\b${fn}\\s*\\(" "${files[@]}" 2>/dev/null | rg -v '^\S+:[0-9]+:\s*(//|/\*|\*)')
done

total=$((hits + bad_reason))
echo "c-banned: $total problem(s)"
if [ "$total" -gt 0 ]; then
  if [ "${LINT_C_REPORT:-0}" = 1 ]; then
    echo "(report only mode: exit 0)"
    exit 0
  fi
  exit 1
fi
