## [2026-11-23T22:00:13Z] core search features and combination benchmark

**Action:** Added seven search feature switches to the C core (HNSW, INT8, BLOCKED, HYBRID, BATCH4, SIMD, PARTITION). Exact combinations stay bitwise equal to the reference search. A repeated benchmark measured all 96 valid combinations, and the default became `INT8+SIMD`.
**Pages updated:** architecture, gaps.
**Sources:** `engine/miltoast.h`, `engine/miltoast.c`, `engine/test_kernels.c`, `engine/test_features.c`, `engine/fuzz_diff.c`, `engine/test_load.c`, `engine/bench_combos.c`, `docs/intent/core/`, `docs/reports/feature-combinations.md`.
**Verification:** `make test` (kernel, feature, fuzz, and load tests), `go test -race ./...`, and `go vet ./...` passed.
**Limits:** One benchmark machine and one query thread. Collection options are not in the snapshot. The CLI and the cluster do not expose the new features.
