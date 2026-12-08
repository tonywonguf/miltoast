# Core Requirements

EARS requirements for [the core design](core-design.md), prefix `CORE`. Markers are `[x]` implemented, `[ ]` active gap, and `[D]` deferred; implemented items have passing annotated tests. Numeric formulas, error ordering, and payload accounting are defined in the owning design.

## Collections and Identity

- [x] **CORE-001**: When creating a collection with valid unique name, dimension, and metric within the database capacity limit, the in-memory core shall create an empty collection with that schema.
- [x] **CORE-002**: If an operation supplies a collection name outside the 1–128 character ASCII pattern `[A-Za-z0-9_.-]+`, then the in-memory core shall reject it with `INVALID_NAME`.
- [x] **CORE-003**: If collection creation supplies a dimension outside 1–4096 inclusive, then the in-memory core shall reject it with `INVALID_DIMENSION`.
- [x] **CORE-004**: If collection creation supplies a metric other than squared L2, cosine, or negative inner product, then the in-memory core shall reject it with `INVALID_METRIC` where the typed API permits representing that input.
- [x] **CORE-005**: If collection creation repeats an existing valid collection name after schema validation, then the in-memory core shall reject it with `COLLECTION_EXISTS`.
- [x] **CORE-006**: If a record operation or search names a nonexistent collection using a valid name, then the in-memory core shall reject it with `COLLECTION_NOT_FOUND`.
- [x] **CORE-007**: If a record operation supplies an ID outside the 1–128 character ASCII pattern `[A-Za-z0-9_.-]+`, then the in-memory core shall reject it with `INVALID_ID`.
- [x] **CORE-008**: The in-memory core shall scope record identity to the containing collection.

## Validation and State

- [x] **CORE-009**: If insert, replace, or search supplies a vector with a different component count from an existing collection's dimension, then the in-memory core shall reject it with `DIMENSION_MISMATCH` after preceding validation succeeds.
- [x] **CORE-010**: If insert, replace, or search supplies a NaN or infinite binary32 component to an existing collection, then the in-memory core shall reject it with `NON_FINITE_VECTOR` after shape validation succeeds.
- [x] **CORE-011**: If insert, replace, or search supplies a zero-norm vector to an existing cosine collection, then the in-memory core shall reject it with `ZERO_NORM` after component validation succeeds.
- [x] **CORE-012**: When an in-memory core mutation returns an error, the core shall preserve the database's observable records, collection schemas, and logical capacity usage from before that call.
- [x] **CORE-013**: When a caller modifies a vector supplied to a completed successful insert or replace, the in-memory core shall preserve the stored value from that completed call.
- [x] **CORE-014**: When a caller modifies vector data returned by get, the in-memory core shall preserve its stored record value.
- [x] **CORE-015**: When a serialized in-memory core mutation completes successfully, the next core operation shall observe the resulting state.
- [x] **CORE-016**: If a core operation violates multiple validation conditions, then the in-memory core shall return the first applicable error in the operation-specific validation order defined in the core design.

## Mutations and Lookup

- [x] **CORE-017**: When insert receives a valid vector and missing ID within capacity in an existing collection, the in-memory core shall store that record.
- [x] **CORE-018**: If insert receives an existing ID after vector validation succeeds, then the in-memory core shall reject it with `RECORD_EXISTS`.
- [x] **CORE-019**: When replace receives a valid vector for an existing ID, the in-memory core shall replace that record's vector.
- [x] **CORE-020**: If replace names a missing ID in an existing collection after vector validation succeeds, then the in-memory core shall reject it with `RECORD_NOT_FOUND`.
- [x] **CORE-021**: When get names an existing record, the in-memory core shall return its stored vector value.
- [x] **CORE-022**: If get names a missing ID in an existing collection, then the in-memory core shall reject it with `RECORD_NOT_FOUND`.
- [x] **CORE-023**: When delete names an existing record, the in-memory core shall remove that record.
- [x] **CORE-024**: When delete completes in an existing collection, the in-memory core shall return true exactly when the named record existed immediately before that call.

## Search

- [x] **CORE-025**: When search receives a valid query for an existing collection, the in-memory core shall compute distances using that collection's metric formula and binary64 accumulation defined in the core design.
- [x] **CORE-026**: When search receives a valid query for an existing collection, the in-memory core shall rank all visible records by ascending computed distance followed by ascending ASCII ID bytes for equal distances.
- [x] **CORE-027**: When search receives valid query and k in an existing collection, the in-memory core shall return exactly the first `min(k, record_count)` ranked entries.
- [x] **CORE-028**: When search returns a record entry, the in-memory core shall include its ID and finite distance.
- [x] **CORE-029**: If search supplies k outside the integer range 0–1000 inclusive, then the in-memory core shall reject it with `INVALID_K` after vector validation succeeds, where the typed API permits representing that input.
- [x] **CORE-030**: When search receives k equal to zero or an empty existing collection, the in-memory core shall perform normal query and k validation before returning any result.
- [x] **CORE-031**: When search computes a distance numerically equal to zero, the in-memory core shall expose that distance as positive zero.

## Capacity

- [x] **CORE-032**: If collection creation would exceed 16 collections after preceding validation succeeds, then the in-memory core shall reject it with `CAPACITY_EXCEEDED`.
- [x] **CORE-033**: If insert would exceed 100,000 records in its collection after preceding validation succeeds, then the in-memory core shall reject it with `CAPACITY_EXCEEDED`.
- [x] **CORE-034**: If insert would exceed 536,870,912 bytes of database-wide stored binary32 component payload after preceding validation succeeds, then the in-memory core shall reject it with `CAPACITY_EXCEEDED`.
- [x] **CORE-035**: When a record is deleted, the in-memory core shall release its dimension-times-four-byte logical payload charge.
- [x] **CORE-036**: When replace succeeds, the in-memory core shall preserve that record's logical payload charge.
- [x] **CORE-037**: Before allocating storage for an incoming core request, the in-memory core shall validate representable size calculations using checked integer arithmetic.
- [x] **CORE-038**: If allocation fails during an in-memory core operation, then the core shall return `OUT_OF_MEMORY` without publishing partial logical state.
- [x] **CORE-039**: When a C caller releases a search result through the core API, the core shall release all memory it allocated for that result.
- [x] **CORE-040**: If a C caller passes a null required name, ID, vector, or result pointer to a valid database operation, then the core shall return the corresponding invalid-input error without changing logical state.

## Private Snapshot Codec

- [x] **CORE-041**: When the private snapshot codec serializes a valid database, it shall encode every collection schema and record vector in the deterministic version-1 format defined by the core design.
- [x] **CORE-042**: When the private snapshot codec decodes a supported complete snapshot, it shall return a database with the same collection schemas and binary32 record values.
- [x] **CORE-043**: If snapshot decoding encounters truncation, trailing bytes, duplicate identities, invalid core values, or an unsupported version, then it shall fail without exposing a partially restored database.

## Search Features

The core design section "Search Features" defines the seven switches, the invalid pair, the screening bound, and the hybrid score.

- [x] **CORE-044**: If collection options contain an unknown feature bit, both `HNSW` and `BLOCKED`, or a partition count or HNSW parameter outside its range, then the in-memory core shall reject them with `INVALID_OPTIONS` and shall not create a collection.
- [x] **CORE-045**: When a collection is created with valid options, the in-memory core shall store the options with the defaults filled in, and `mt_collection_options` shall return them. `mt_create` shall use the default options, and the default shall be an exact combination.
- [x] **CORE-046**: When a collection without `HNSW` is searched, the in-memory core shall return the same IDs and the same binary64 distances, in the same order, as the reference search, for each combination of the other switches.
- [x] **CORE-047**: When a collection with `HNSW` is searched, the in-memory core shall return `min(k, record_count)` hits, sorted by distance and then ID, and each distance shall be the reference distance of that record.
- [x] **CORE-048**: If an allocation fails during insert, replace, delete, or text update of a collection with switches, then the in-memory core shall return `OUT_OF_MEMORY` or complete the operation, and a failed operation shall not change records, text, or search results.
- [x] **CORE-049**: While `SIMD` is set, the in-memory core shall use the fastest kernel table that the CPU supports, unless `MILTOAST_KERNEL=scalar` is set. Each kernel result shall be within the documented error bound of the binary64 value.
- [x] **CORE-050**: When `mt_set_text` gets a valid record and text in a collection with `HYBRID`, the in-memory core shall replace the text of that record. It shall return `FEATURE_DISABLED` without `HYBRID`, `INVALID_TEXT` for text that is not printable ASCII or is longer than 65535 bytes, and `RECORD_NOT_FOUND` for a missing record.
- [x] **CORE-051**: If `mt_search_hybrid` gets a ratio outside 0 to 1, invalid text, an invalid k, or a vector of the wrong length, then the in-memory core shall reject the search with `INVALID_OPTIONS`, `INVALID_TEXT`, `INVALID_K`, or `DIMENSION_MISMATCH`.
- [x] **CORE-052**: When `mt_search_hybrid` succeeds, the in-memory core shall return the top k records by the hybrid score `max(r * vector_score, (1 - r) * bm25 / best_bm25)`, sorted by `1 - score` and then ID.

## Milestone Boundary

The C core remains a volatile, serialized, exact-search engine. It does not own disk persistence, cluster membership, or a network interface. The Go CLI's local journal is specified by CLI requirements; replicated durability and HTTP/JSON behavior are specified by the CLUSTER requirements. Metadata filtering, bulk operations, and concurrent calls remain outside the current requirements.
