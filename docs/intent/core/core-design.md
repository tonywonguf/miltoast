---
parent: high-level-design
prefix: CORE
---

# Collection and Exact-Search Core

Approved for the in-memory core milestone. The [questionnaire](../../core-questionnaire.md) records the chosen boundaries.

## Context and Design Philosophy

The core provides one exact, volatile reference for collection operations and nearest-neighbor search. It owns validation and state so adapters cannot bypass behavior. It follows the [root design](../../high-level-design.md); metrics, collections, and record identities use that document's vocabulary.

## Data Model and Ownership

A database holds named collections. Each collection has an immutable dimension and metric, plus a growable record array and a fixed-size bucket index from record ID to array position. Deletion rebuilds that collection's bucket index. Inputs are copied into owned storage; returned data cannot mutate stored vectors. Drop and schema migration are outside the initial surface.

Names and IDs: 1–128 ASCII characters from `[A-Za-z0-9_.-]`, compared case-sensitively by ASCII byte order. IDs are unique within a collection, not across the database. These constraints avoid Unicode normalization and locale-dependent ties.

Vectors: dense IEEE-754 binary32 components; dimensions 1–4096 inclusive. Core callers supply binary32 values. The Go CLI rejects non-finite input and conversion overflow before calling the C core. The core independently validates binary32 inputs. See the [CLI design](../cli/cli-design.md).

The cluster uses a private C snapshot codec, separate from the public C ABI. The version-1 payload begins with `MTSNP001` and a little-endian `u32` collection count. Each collection, sorted by ascending name bytes, encodes a `u32` name length, name bytes, `u32` dimension, `u8` metric (`0` L2, `1` cosine, `2` inner product), and `u32` record count. Each record, sorted by ascending ID bytes, encodes a `u32` ID length, ID bytes, then its dimension many little-endian IEEE-754 binary32 components. The Go snapshot envelope owns consensus position, cluster identity, format version, and SHA-256 checksum. Decoding requires exact input consumption and validates all existing core invariants. It constructs a new database and publishes it only after every field validates; failure does not expose partial state. Snapshot calls are serialized with all other core operations.

## Operations

The C engine exposes an opaque database pointer and functions for the operations below. It owns stored vectors and allocated search results; callers pass borrowed vectors only for a call and free returned results through the C API. A failed allocation reports `OUT_OF_MEMORY` without changing logical state. A database is destroyed explicitly; all calls are serialized by the caller. Public C entry points return status codes instead of aborting on invalid input.

| Operation | Result | Important outcomes |
| --- | --- | --- |
| create_collection(name, dimension, metric) | success | Duplicate name is an error, even for identical schema. |
| insert(collection, id, vector) | success | Existing ID is an error. |
| replace(collection, id, vector) | success | Missing ID is an error; no implicit upsert. |
| get(collection, id) | owned vector | Missing ID is an error. |
| delete(collection, id) | deleted boolean | Missing ID returns false in an existing collection. |
| search(collection, query, k) | ordered (ID, distance) entries | Missing collection is an error; empty collection returns an empty list. |

Every operation is synchronous, one at a time. Successful mutation is visible to the next call. There are no batches, transactions, handles into mutable storage, automatic IDs, or concurrent-use guarantees. A CLI may process multiple commands in one process; a process exit loses every record in this milestone.

## Validation and Errors

Validate the entire request before changing state. Logical state, including capacity accounting, remains unchanged on every returned operation error. If allocating a new record, first allocate and copy its ID and vector, then publish it in the collection. Replacement allocates and copies a new vector before releasing the old one. Search results are all-or-error on allocation failure. Do not promise recovery from process termination, runtime abort, or operating-system out-of-memory termination.

Error categories: `INVALID_NAME`, `INVALID_DIMENSION`, `INVALID_METRIC`, `COLLECTION_EXISTS`, `COLLECTION_NOT_FOUND`, `INVALID_ID`, `DIMENSION_MISMATCH`, `NON_FINITE_VECTOR`, `ZERO_NORM`, `INVALID_K`, `RECORD_EXISTS`, `RECORD_NOT_FOUND`, `CAPACITY_EXCEEDED`, and `OUT_OF_MEMORY`. Null required pointers and invalid C string bytes return the corresponding invalid-input error; an invalid database handle is outside the API contract.

Typed API representation may make an invalid metric unrepresentable; otherwise reject it. Reject invalid name/ID syntax before lookup. For valid syntax, look up the collection before checking vector shape, values, or k. For search, then validate shape, components, cosine norm, and k in that order. For insert/replace, then validate shape, components, cosine norm, record existence condition, and capacity in that order. For create, validate name, dimension, and metric before checking duplicate name. This ordering gives multiply-invalid requests predictable errors.

Resource limits: at most 16 collections per database, 100,000 records per collection, k in 0–1,000 inclusive, and 512 MiB total stored vector-component payload per database. Charge exactly `dimension * 4` bytes per record; replacement changes no payload charge because collection dimensions are fixed. Deletion returns that payload allowance. Check sizes before allocation using checked integer arithmetic.

This is a logical payload limit, not a hard process-memory limit. IDs, maps, allocator overhead, results, and caller buffers consume extra memory. Only a later server/process resource contract could bound the whole process. Capacity errors are explicit; records are never evicted automatically.

## Exact Ranking

Accepted metrics:

- Squared L2: `sum((q[i] - x[i])^2)`.
- Inner-product distance: `-sum(q[i] * x[i])`.
- Cosine distance: `1 - clamp(dot(q, x) / (norm(q) * norm(x)), -1, 1)`.

Convert binary32 components to binary64 before subtraction, multiplication, and accumulation. Accumulate in increasing component order. Reject zero-norm stored vectors and queries only for cosine; zero vectors are valid for squared L2 and inner product. Normalize signed zero in reported distances to positive zero. No fused/reassociated or SIMD reduction is part of the initial numeric contract.

With finite binary32 components and at most 4096 dimensions, binary64 intermediates have ample magnitude range for these formulas. This does not promise bitwise equality across all hardware or later optimized implementations. Tests use hand-derived exact examples and absolute/relative tolerances for non-exact examples. Ranking uses actual computed distances, not an epsilon equivalence class.

Score every record; sort by ascending distance and then ascending ID bytes. Return the first `min(k, record_count)` entries. Search validates even when k is zero or the collection is empty. The initial full sort is intentionally straightforward: O(ND + N log N) time and O(N) score storage. A bounded top-k heap is a later optimization measured against this behavior, not a prerequisite.

## Search Features

Seven switches change how the core stores and searches vectors. Each switch is one bit of `mt_options.features`, and each collection has its own options. The reference search (no switches) is the exact search of the first milestone, and its code did not change. The options are not in the snapshot or the journal. Thus a decoded or replayed collection gets the default options.

| Switch | Bit | Function | Source of the idea |
| --- | --- | --- | --- |
| `HNSW` | 0x01 | Approximate graph index (hierarchical navigable small world) | redis |
| `INT8` | 0x02 | Screening with int8 codes, one scale for each vector | redis |
| `BLOCKED` | 0x04 | Blocks of 64 records, norm decomposition, top-k heap | faiss |
| `HYBRID` | 0x08 | BM25 keyword index and a ratio merge with vector search | meilisearch |
| `BATCH4` | 0x10 | Kernels that score four stored vectors in one pass | elasticsearch |
| `SIMD` | 0x20 | Kernel table selected at run time (AVX2 and FMA) | kitty, tesseract |
| `PARTITION` | 0x40 | Disjoint partitions, searched in parallel threads | seaweedfs |

Only the public descriptions of these projects were used. No code was copied.

### Invalid pair

`HNSW` with `BLOCKED` is not valid. `BLOCKED` changes the order of a linear scan, and an HNSW search has no linear scan. All other pairs are valid, so 96 of the 128 combinations are valid. `HYBRID` adds a text index and the operation `mt_search_hybrid`. On a workload that has only vectors, `HYBRID` has no effect on `mt_search`.

### Exact search with screening

A combination without `HNSW` is exact. Its results are equal, bit for bit, to the reference results. The core does a screen and then a rescore:

1. A binary32 kernel gives a screening value `s` and an error bound `e` for each record. For a dot product of length n, `e = 2 * gamma(n + 8) * scale + (2n + 8) * 2^-149`, where `gamma(n) = n*u / (1 - n*u)`, `u = 2^-24`, and `scale` is the sum of the absolute values of the products. With `INT8`, the bound also contains the stored quantization error `|v - decoded(v)|`.
2. `T` is the k-th smallest value of `s + e`.
3. Each record with `s - e <= T` is a candidate. No record outside the candidates can be in the true top k.
4. The core computes the reference binary64 distance of each candidate, and sorts by distance and then ID.

If `s` or `e` is not finite, the record gets `s = 0` and `e = infinity`, so it is always a candidate. A debug build with `MT_CHECK_BOUNDS` stops when a reference distance is outside `[s - e, s + e]`. The differential fuzz test uses this build.

### Approximate search

With `HNSW`, each record gets a level from a hash of its ID. The defaults are M = 16, efConstruction = 200, and efSearch = 64. The neighbor choice uses the diversity rule. A record keeps at most M/4 links to exact duplicates of its own vector, chosen by a hash of both IDs. Without this rule, a large group of equal vectors became unreachable after deletes. A delete links the neighbors of the removed record to each other. Insert and replace calculate the new links before they change state, so an allocation failure does not change the graph. The final candidates get the reference distance. If the record count is not more than `efSearch * partitions`, or if the graph returns fewer than `min(k, count)` records, the search does an exact scan.

### Hybrid score

For a ratio `r` in `[0, 1]`, the hybrid score of a record is `max(r * vs, (1 - r) * bm25 / best_bm25)`. `vs` is `1 / (1 + d)` for squared L2, `1 - d / 2` for cosine, and `1 / (1 + exp(d))` for inner product. BM25 uses k1 = 1.2 and b = 0.75. A token is a run of ASCII letters and digits, in lowercase, cut at 64 characters. The reported distance is `1 - score`. Equal distances sort by ID.

### Kernels and partitions

The kernel table is selected one time, with `pthread_once`. The environment variable `MILTOAST_KERNEL=scalar` selects the portable table. With `PARTITION`, the core uses P partitions (default 4, range 2 to 64). Flat search splits the slots into P ranges. HNSW keeps P graphs, and a record goes to graph `hash(id) % P`. Threads start only when the collection has 8192 records or more. The partial results merge with one global threshold, so the result is the same as without partitions.

### Delete

Delete moves the last record into the removed slot and fixes the hash chains. The first milestone moved all later records and rebuilt the hash table. The order of records in memory is not visible, because search sorts by distance and ID.

### Default and evidence

`MT_DEFAULT_FEATURES` in `engine/miltoast.c` sets the default. The [benchmark report](../../reports/feature-combinations.md) gives the Pareto front of each workload and the reason for the default. The default must be exact. The benchmark of 2026-11-23 chose `INT8+SIMD`. It gives the same recall as the reference and 5.8 to 17.8 times its QPS, with better p50 and p99. It uses 11% to 35% more memory.

This milestone used one approval for all phases (design, requirements, tests, code), because the user asked for all seven ideas in one change on 2026-11-23 (Murmel task a634a0c8).

## State Transitions

- Absent collection → empty collection on successful create.
- Missing record → stored record on successful insert.
- Stored record → replacement vector on successful replace.
- Stored record → absent on successful delete.
- Failed mutation → identical observable records and schemas.
- Process exit → no retained state in this milestone.

Record lookup, search, deletion, and replacement are scoped to one collection. Collection IDs must never collide through shared backing maps.

## Decisions & Alternatives

Selections below apply to the first milestone.

| Decision | Chosen | Alternatives | Rationale |
| --- | --- | --- | --- |
| Reference algorithm | Exhaustive scan and full sort | Heap top-k; approximate search | Smallest transparent oracle with deterministic ordering. |
| Value representation | Owned binary32 vectors, binary64 arithmetic | Binary64 storage; quantized vectors | Common compact representation without reduced-range accumulation. |
| Identity | Restricted ASCII strings | Unsigned integers; Unicode strings | Human-readable CLI data and portable total ordering. |
| Mutation API | Strict insert and replace; idempotent delete | Upsert-only; error on missing delete | Detect accidental replacement while making deletion retries harmless. |
| Schema | Immutable dimension and metric | In-place schema mutation | Prevent reinterpretation of stored vectors. |
| Resource policy | Reject before exceeding logical limits | Unbounded growth; eviction | Predictable admission without discarding records. |
| Concurrency | Serialized typed calls | Shared mutable concurrent core | Establish visible state transitions before synchronization complexity. |
| Search features | Seven switches for each collection; reference search unchanged | One fixed index; a global switch | The benchmark can measure each combination, and exact mode stays the oracle. |
| Exact acceleration | Binary32 screen with a proven bound, then binary64 rescore | Binary32 results; tolerance tests | Results stay equal, bit for bit, to the reference. |
| Option storage | Options in memory only | New snapshot and journal version | The cluster protocol and journal format do not change. |

## Open Questions & Future Decisions

The C library remains an in-memory engine. The Go CLI's optional local journal and the fixed-replica cluster's durable log are adapter/orchestration concerns defined in the [CLI design](../cli/cli-design.md) and [cluster design](../cluster/cluster-design.md). Approximate indexing is the `HNSW` switch (section "Search Features"). The exact-search contract stays in force for each combination without `HNSW`. Changes to core behavior cascade into [core requirements](core-specs.md) and tests.

## References

- [Root design](../../high-level-design.md)
- [Core requirements](core-specs.md)
- [Cluster snapshot and recovery design](../cluster/cluster-design.md)
- [Edge-case and coverage review](../../core-review.md)
- [Numeric fixture candidates](../../../tests/fixtures/core-search.json)
