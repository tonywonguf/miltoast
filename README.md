# Miltoast

An in-memory vector database core in C11, with a C library and a local Go CLI. The default search is exact: it screens records with INT8 codes and SIMD kernels, then computes the final distances in double precision. An HNSW index gives approximate search as an option of the C library.

The C library is **volatile**: it keeps all data in memory. The CLI can keep a command journal on disk (`--db`). Replication and sharding are not implemented.

## Search features

Each collection has seven switches. `mt_create` uses INT8 and SIMD. `mt_create_ex` sets any valid combination.

| Switch | Function |
|---|---|
| `HNSW` | Approximate graph index |
| `INT8` | Screening with int8 codes, then exact rescoring. The float32 vectors stay in memory |
| `SIMD` | AVX2 and FMA kernels, selected at run time on x86-64. Other CPUs use portable C |
| `BATCH4` | Kernels that score four stored vectors in one pass |
| `BLOCKED` | Blocks of 64 records and a top-k heap |
| `PARTITION` | Partitions that run in parallel threads |
| `HYBRID` | BM25 keyword index, merged with vector search by `mt_search_hybrid` |

`HNSW` with `BLOCKED` is not valid, so 96 combinations are valid. The CLI always uses the default. It has no command for HNSW or keyword search.

Limits: 16 collections, 100,000 records for each collection, dimension 4096, and 512 MiB of vector data.

## Benchmark

SIFT 100k (100,000 vectors, dimension 128, squared L2), one query thread, AMD Ryzen 7 4800H, 2026-11-23. The values are means of 3 runs.

| Configuration | Queries per second | p99 | recall@10 | Heap |
|---|---|---|---|---|
| Reference exact search (no switches) | 34.0 | 30.9 ms | 1.000 | 57.7 MiB |
| `INT8+SIMD` (default, exact) | 604 | 1.76 ms | 1.000 | 73.7 MiB |
| `HNSW+INT8+BATCH4+SIMD` (approximate) | 8,622 | 145 us | 0.985 | 89.5 MiB |

The default has 17.8 times the throughput of the reference, and its results are equal to the reference, bit for bit. The HNSW index takes 28.6 seconds to build. The default build takes 0.14 seconds.

The benchmark ran all 96 valid combinations on siftsmall and SIFT 100k, and the 48 with `HYBRID` on BEIR SciFact, in shuffled order with 95% confidence intervals. See the [report](docs/reports/feature-combinations.md) and the [procedure](bench/README.md).

## Run

Requires a C11 compiler, Go with cgo, and Make. No third-party packages.

```sh
make test
CGO_ENABLED=1 go run ./cmd/miltoast
# Or keep the CLI database across restarts:
CGO_ENABLED=1 go run ./cmd/miltoast --db ./miltoast.wal
```

Example interactive session:

```text
create examples 2 l2
insert examples a 1 0
insert examples b -1 0
search examples 2 0 0
get examples a
delete examples a
exit
```

Without `--db`, commands use an in-memory database and data is lost on exit. With `--db PATH`, the CLI replays and synchronizes a checksummed command journal so successful mutations survive restart; only one process may open a journal at a time. The journal is append-only and currently has no compaction, so repeated updates and deletes consume increasing disk space. The C library API remains in-memory only.

Commands use ASCII whitespace-separated tokens. `help` prints their forms. Output for search is one `ID DISTANCE` per row followed by `end`; errors go to stderr without closing the session. Vector values must be finite float32 numbers. Names and IDs contain 1–128 ASCII letters, digits, `_`, `-`, or `.`. Supported metrics: `l2` (squared L2), `cosine`, and `ip` (negative inner product); smaller distances rank first, with ID as a tie-breaker. See [the CLI design](docs/intent/cli/cli-design.md) for limits and data-lifetime semantics.

## C library

`engine/miltoast.h` is the standalone C API; `make libmiltoast.a` builds a static library. Link it with `-lm`. Call `mt_free` for the database, `mt_vector_free` for `mt_get` output, and `mt_results_free` for search results. Pass valid database handles and serialize operations on a handle. All input vectors are borrowed for the duration of a call; retained vectors are copied.

## Checks and direction

`make test` runs C tests with address/undefined-behavior sanitizers, allocation failure checks, a payload-boundary check, a differential fuzz test against the reference search, a load test, and Go CLI integration tests. `make bench` times insertion and one exact search over 100,000 vectors of dimension 768; it is not a latency guarantee.

The [high-level design](docs/high-level-design.md), [core design and requirements](docs/intent/core/), and [CLI design and requirements](docs/intent/cli/) govern current behavior. [Milestone boundaries](docs/core-questionnaire.md) separate the later work. The [review](docs/core-review.md) records edge cases and verification coverage. Project knowledge lives in [the wiki](wiki/index.md).
