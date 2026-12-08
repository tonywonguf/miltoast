#!/bin/sh
# Run the combination benchmark on the offload laptop, one data set at a time.
# It waits until the scifact embedding is complete, so that the GPU job does not disturb the timings.
# Memory is limited to 8 GB and the priority is low.
set -eu
cd "$HOME/miltoast-bench"
mkdir -p results
until grep -q '^documents' data/scifact/prep.log 2>/dev/null; do sleep 30; done
run() {
	systemd-run --user --scope --quiet -p MemoryMax=8G nice -n 15 ./bench_combos "$@"
}
run --name siftsmall --base data/siftsmall/siftsmall_base.fvecs --query data/siftsmall/siftsmall_query.fvecs \
	--reps 5 > results/siftsmall.csv 2> results/siftsmall.log
run --name scifact --metric cosine --base data/scifact/base.fvecs --query data/scifact/query.fvecs \
	--text data/scifact/base.txt --qtext data/scifact/query.txt --qrels data/scifact/qrels.tsv --ratio 0.5 \
	--reps 5 > results/scifact.csv 2> results/scifact.log
run --name sift100k --base data/sift/sift_base.fvecs --query data/sift/sift_query.fvecs --n 100000 --q 1000 \
	--reps 3 > results/sift100k.csv 2> results/sift100k.log
echo "done" > results/ALL.done
