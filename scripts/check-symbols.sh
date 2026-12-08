#!/bin/sh
# Fail when libmiltoast.a exports a global symbol that is neither in the public
# header nor on the private allow list (test hooks and the snapshot codec). Run after "make libmiltoast.a".
set -eu
lib=${1:-libmiltoast.a}
allow="mt_snapshot_encode mt_snapshot_decode mt_kernel_tables"
defined=$(nm -g --defined-only "$lib" | awk '$2 ~ /^[TDBR]$/ {print $3}' | sort -u)
bad=0
for sym in $defined; do
    if grep -q "\\b$sym\\b" engine/miltoast.h; then continue; fi
    case " $allow " in *" $sym "*) continue ;; esac
    echo "unexpected global symbol: $sym"
    bad=1
done
exit $bad
