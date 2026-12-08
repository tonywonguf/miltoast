# Feature combinations

This report gives the results of the benchmark of 2026-11-23 for the seven search feature switches of the core. It gives the Pareto front of each workload and the default. The core design, section "Search Features", defines the switches. The file [feature-combinations-tables.md](feature-combinations-tables.md) has the full tables for all combinations. The [benchmark procedure](../../bench/README.md) tells you how to do the benchmark again.

## Summary

The default is `INT8+SIMD` (mask `0x22`). It is exact, so its results are bitwise equal to the reference search. On all three workloads, it gives the same recall@10 and the same nDCG@10 as the reference. Its QPS, p50 and p99 are better on all three workloads. Memory and build time are worse. The default does not claim these two metrics.

| Workload | Reference QPS | Default QPS | Speedup | Default p99 (us) | Reference p99 (us) | Memory increase |
| --- | --- | --- | --- | --- | --- | --- |
| siftsmall | 420.0 ± 5.0 | 6241.9 ± 52.1 | 14.9 | 168.4 ± 4.2 | 2481.6 ± 46.7 | 35% |
| sift100k | 34.0 ± 0.5 | 604.2 ± 15.8 | 17.8 | 1762.3 ± 63.2 | 30900.5 ± 294.1 | 28% |
| scifact | 179.1 ± 0.9 | 1035.0 ± 5.2 | 5.8 | 1127.7 ± 14.5 | 6401.9 ± 37.8 | 11% |

For scifact, the reference is `HYBRID` alone and the default row is `INT8+HYBRID+SIMD`, because a hybrid query needs the keyword index.

## Method

The tool `engine/bench_combos.c` builds a collection for each combination, runs all queries, and writes one CSV row for each run. Each run is a separate child process. The order of the combinations is shuffled in each repeat. The tool `bench/analyze` gives the mean and the 95% confidence interval (Student t) of each metric. A value has the form "mean ± half-width of the interval".

The benchmark ran on the offload laptop: AMD Ryzen 7 4800H, 16 logical CPUs, AVX2 and FMA, Linux 6.12. Each data set ran in a `systemd-run` scope with `MemoryMax=8G` and `nice -n 15`. No run failed.

| Workload | Records | Queries | Dimension | Metric | Combinations | Repeats |
| --- | --- | --- | --- | --- | --- | --- |
| siftsmall | 10,000 | 100 | 128 | squared L2 | 96 | 5 |
| sift100k | 100,000 | 1,000 | 128 | squared L2 | 96 | 3 |
| scifact | 5,183 | 300 | 768 | cosine, hybrid ratio 0.5 | 48 | 5 |

The metrics are:

- recall@10: the part of the true top 10 that the search returns. A hit counts when its distance is not more than the tenth true distance.
- nDCG@10: the ranking quality against the BeIR test judgments (scifact only).
- QPS: queries per second for one thread that sends the queries one at a time.
- p50 and p99: the median and the 99th percentile of the time for one query.
- memory: the heap bytes after the build (`mallinfo2`).
- build: the time to insert all records.

The ground truth is the reference search on the same data. For scifact, it is `HYBRID` alone. Recall and nDCG do not change between repeats, so their intervals are zero.

## Valid combinations

The seven switches give 128 masks. The core refuses one pair:

| Pair | Reason |
| --- | --- |
| `HNSW` with `BLOCKED` | `BLOCKED` puts the vectors in tiles for a linear scan. `HNSW` searches a graph and has no linear scan, so the pair has no meaning. |

This pair removes 32 masks, so 96 combinations are valid. `HYBRID` has no effect on a query that has only a vector. The vector workloads measure it to show that it adds no cost. The scifact workload uses only the 48 masks that contain `HYBRID`.

## Pareto front of each workload

A combination is on the Pareto front when no other combination is the same or better on all metrics and better on one. Front P uses all measured metrics. Front R uses only recall@10 and QPS. Memory and build time put many slow combinations on front P, so front R is the more useful list for a choice. The full tables mark each combination.

### siftsmall

| Mask | Switches | Front | recall@10 | QPS | p99 (us) | Memory (MiB) |
| --- | --- | --- | --- | --- | --- | --- |
| 3b | HNSW+INT8+HYBRID+BATCH4+SIMD | P, R | 0.9820 | 19475.0 ± 183.7 | 65.3 ± 1.8 | 12.3 |
| 33 | HNSW+INT8+BATCH4+SIMD | P | 0.9820 | 19091.5 ± 192.3 | 68.2 ± 5.0 | 12.1 |
| 32 | INT8+BATCH4+SIMD | P, R | 1.0000 | 6901.1 ± 95.1 | 155.7 ± 4.0 | 10.4 |
| 22 | INT8+SIMD (default) | none | 1.0000 | 6241.9 ± 52.1 | 168.4 ± 4.2 | 10.4 |
| 00 | reference | P | 1.0000 | 420.0 ± 5.0 | 2481.6 ± 46.7 | 7.7 |

Front P has 20 members. Front R has two members: the fastest HNSW combination and the fastest exact combination.

### sift100k

| Mask | Switches | Front | recall@10 | QPS | p99 (us) | Memory (MiB) |
| --- | --- | --- | --- | --- | --- | --- |
| 33 | HNSW+INT8+BATCH4+SIMD | P, R | 0.9848 | 8622.5 ± 112.6 | 144.8 ± 2.9 | 89.5 |
| 31 | HNSW+BATCH4+SIMD | P, R | 0.9852 | 7612.3 ± 50.1 | 168.8 ± 3.8 | 77.3 |
| 73 | HNSW+INT8+BATCH4+SIMD+PARTITION | P, R | 0.9963 | 3092.9 ± 769.2 | 715.2 ± 387.5 | 89.5 |
| 76 | INT8+BLOCKED+BATCH4+SIMD+PARTITION | P, R | 1.0000 | 956.3 ± 27.9 | 1634.0 ± 455.4 | 73.7 |
| 32 | INT8+BATCH4+SIMD | P | 1.0000 | 662.1 ± 17.1 | 1646.6 ± 164.1 | 73.7 |
| 22 | INT8+SIMD (default) | none | 1.0000 | 604.2 ± 15.8 | 1762.3 ± 63.2 | 73.7 |
| 00 | reference | P | 1.0000 | 34.0 ± 0.5 | 30900.5 ± 294.1 | 57.7 |

Front P has 22 members. HNSW builds take 28 to 48 seconds here, but an exact build takes less than 0.15 seconds.

### scifact

| Mask | Switches | Front | recall@10 | nDCG@10 | QPS | p99 (us) | Memory (MiB) |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 3b | HNSW+INT8+HYBRID+BATCH4+SIMD | P, R | 0.9863 | 0.6944 | 1332.5 ± 6.1 | 916.1 ± 14.2 | 66.2 |
| 2a | INT8+HYBRID+SIMD (default with HYBRID) | P, R | 1.0000 | 0.6933 | 1035.0 ± 5.2 | 1127.7 ± 14.5 | 65.3 |
| 3a | INT8+HYBRID+BATCH4+SIMD | none | 1.0000 | 0.6933 | 891.5 ± 6.0 | 1295.6 ± 14.3 | 65.3 |
| 08 | HYBRID (reference) | P | 1.0000 | 0.6933 | 179.1 ± 0.9 | 6401.9 ± 37.8 | 59.0 |

Front P has 12 members. The nDCG@10 of HNSW is a little higher, because HNSW returns some different documents. This is not a quality gain of the method.

## Findings

1. `SIMD` gives the largest single gain for exact search: 6.7 times the reference QPS on siftsmall.
2. `INT8` with `SIMD` doubles the exact QPS again, because most records fail the screen and do not get a full distance. The cost is one byte for each dimension of each record.
3. `BATCH4` helps at dimension 128 (10% more QPS on siftsmall and sift100k). At dimension 768 it is 14% slower on scifact.
4. `PARTITION` gives the fastest exact search on sift100k (956 QPS), but its p50 and p99 intervals are wide. It also starts threads for each query. On the small sets it gives no gain.
5. `BLOCKED` gives no clear gain and adds a copy of the vectors.
6. `HNSW` gives the highest QPS (19,475 on siftsmall and 8,623 on sift100k) at recall@10 of 0.98 to 0.99. The build is 200 times slower than an exact build on sift100k.
7. `HYBRID` adds no measured cost to a vector query.

## Choice of the default

The rules for the default are:

1. The default must be exact.
2. It must not be worse than the reference on a metric that it claims: recall@10, nDCG@10, QPS, p50 and p99.
3. It must be good on all three workloads, not only on one.
4. It must not start threads or have wide intervals.

`INT8+SIMD` obeys all four rules. The analysis gives "better" for QPS, p50 and p99 on each workload, because the 95% intervals do not overlap. It gives "same" for recall and nDCG.

Two alternatives were near:

- `INT8+BATCH4+SIMD` is 10% faster at dimension 128 but 14% slower at dimension 768. Embedding vectors usually have many dimensions, so the default does not use `BATCH4`.
- `INT8+BLOCKED+BATCH4+SIMD+PARTITION` is the fastest exact combination on sift100k, but it breaks rule 4 and is not faster on the small sets.

`HNSW` is not in the default because it is approximate. A user can set it for each collection with `mt_create_ex`.

## Costs of the default

- Memory: 11% to 35% more heap, because of the int8 codes.
- Build: the build time of sift100k increases from 0.074 ± 0.017 to 0.140 ± 0.011 seconds.

## Limits

- One machine and one thread for queries. The results on another CPU can be different.
- The data sets are small. sift100k is the largest, with 100,000 records.
- The options are not in the snapshot yet. A collection that a snapshot restores gets the default options.
