# Combination benchmark

This folder holds the tools that measure each valid combination of the search feature switches. The [report](../docs/reports/feature-combinations.md) gives the results. The core design, section "Search Features", defines the switches.

## Data sets

| Name | Records | Queries | Dimension | Metric | Source |
| --- | --- | --- | --- | --- | --- |
| siftsmall | 10,000 | 100 | 128 | squared L2 | ANN_SIFT10K, `ftp://ftp.irisa.fr/local/texmex/corpus/siftsmall.tar.gz` |
| sift100k | 100,000 (first records of SIFT1M) | 1,000 | 128 | squared L2 | ANN_SIFT1M, `ftp://ftp.irisa.fr/local/texmex/corpus/sift.tar.gz` |
| scifact | 5,183 | 300 (test queries with judgments) | 768 | cosine | BeIR scifact, embedded with the Ollama model `nomic-embed-text` |

The ground truth is the result of the reference search (no switches) on the same data. For scifact, the reference is `HYBRID` alone, which uses exact vector search. scifact also gives nDCG@10 against the BeIR test judgments.

## Procedure

Do these steps on a Linux host with at least 8 GB of free memory. The benchmark of 2026-11-23 used the offload laptop (16 cores, AVX2 and FMA).

1. On the build host, build a static binary:

   ```sh
   make bench-combos
   ```

2. Copy `/tmp/bench_combos` and `bench/run_bench.sh` to `~/miltoast-bench/` on the benchmark host.
3. Download and extract `siftsmall.tar.gz` and `sift.tar.gz` into `~/miltoast-bench/data/`.
4. Get the scifact data into `~/miltoast-bench/data/scifact/`. The script `fetch_scifact.py` uses only the Python standard library:

   ```sh
   python3 -I bench/data/fetch_scifact.py ~/miltoast-bench/data/scifact
   curl -sSfL -o ~/miltoast-bench/data/scifact/test.tsv https://huggingface.co/datasets/BeIR/scifact-qrels/resolve/main/test.tsv
   python3 -I bench/data/prep_scifact.py ~/miltoast-bench/data/scifact nomic-embed-text
   ```

   The last command needs a local Ollama server with the model `nomic-embed-text`.
5. Start the runner. It operates the three data sets in sequence, with a memory limit of 8 GB and a low priority:

   ```sh
   cd ~/miltoast-bench && nohup ./run_bench.sh > run.log 2>&1 &
   ```

6. When `results/ALL.done` exists, copy the CSV files to `bench/results/` and make the report tables:

   ```sh
   go run ./bench/analyze bench/results/siftsmall.csv bench/results/sift100k.csv bench/results/scifact.csv
   ```

Each run is a separate child process. The order of the combinations is shuffled in each repeat. The analysis gives the mean and the 95% confidence interval (Student t) of each metric.
