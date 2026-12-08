# Repository State

TLDR: A C engine with exact search by default and seven optional search features (one approximate), and Go CLI with optional local journaling are implemented; the approved fixed three-node cluster and server entry point are documented but not implemented.

## Components

`engine/miltoast.h` defines a C API for named collections and insert, replace, get, delete, and top-k search. `mt_create_ex` takes feature switches: `HNSW` (approximate graph index), `INT8`, `BLOCKED`, `HYBRID` (keyword index and hybrid merge), `BATCH4`, `SIMD`, and `PARTITION`. `HNSW` with `BLOCKED` is refused. Exact combinations return results bitwise equal to the reference search. The default is `INT8+SIMD`; see the [benchmark report](../docs/reports/feature-combinations.md). `engine/miltoast.c` owns record arrays, a collection-local hash bucket index, validation, payload accounting, and distance calculations. Vectors are copied into engine-owned storage. Results are released through the C API. Callers serialize operations on a database handle.

`cmd/miltoast/main.go` currently implements the local command adapter. It compiles the C engine through cgo and accepts line-oriented ASCII commands. Without `--db`, it warns that process exit loses data. With `--db PATH`, it replays a checksummed append-only command journal and synchronizes each successful mutation before output; journal files are owner-only and locked to one process. The C library API remains volatile. Go owns input conversion, formatting, and optional CLI journaling; C owns collection behavior. The approved `miltoast serve --config` server entry point is specified but not implemented. `go.mod` has no third-party modules. `Makefile` builds the independent C static library and runs tests and the benchmark.

The [high-level design](../docs/high-level-design.md), [core design](../docs/intent/core/core-design.md), [CLI design](../docs/intent/cli/cli-design.md), and [cluster design](../docs/intent/cluster/cluster-design.md) are authoritative for intended behavior. Implemented EARS requirements have direct C and Go tests. The private core snapshot codec is implemented; cluster-managed persistence and recovery remain active gaps. The wiki documents observed repository state, not substitute requirements.

## Verification

`make test` passed with C address/undefined-behavior sanitizers, allocation-failure injection for mutations, record and payload limit checks, Go tests against eight numeric fixtures, and journal recovery/locking tests. `go vet ./...` passed. `make bench` inserted 100,000 vectors of dimension 768 and ran one exact search on an AMD Ryzen 5 3600, Linux x86_64: 0.246 seconds of CPU for insertion and 0.083 seconds for search in one run. These are not service-level objectives or multi-run statistical results. On 2026-11-23, `make test` also ran kernel checks against a binary64 reference, all 96 valid feature combinations, a differential fuzz test against the old core, and a load test. A repeated benchmark with 95% intervals measured each combination on siftsmall, sift100k, and scifact on an AMD Ryzen 7 4800H.

See [[gaps]] for missing guarantees and [[index]] for navigation.
