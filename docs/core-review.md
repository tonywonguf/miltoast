# Core Design Review

The first milestone is an in-memory C engine and Go CLI. These checks describe scope, not implementation proof.

## Coverage map

| Area | Requirements | Verification |
| --- | --- | --- |
| Collections and identity | CORE-001–CORE-008 | Names, schema, duplicate creation, missing collections, cross-collection IDs. |
| Validation and visibility | CORE-009–CORE-016 | Vector shape and values, cosine zero norm, error precedence, ownership and state preservation. |
| Mutations and lookup | CORE-017–CORE-024 | Insert/replace/get/delete, missing and duplicate IDs. |
| Ranking | CORE-025–CORE-031 | Independent exact oracle, three metrics, stable ties, zero k, finite distances. |
| Capacity and C ownership | CORE-032–CORE-040 | Limits, accounting, allocation failure, result release, null pointers. |
| Local adapter | CLI-001–CLI-012 | Commands, output, errors, overflow lines, EOF, session retention. |

The eight cases in `tests/fixtures/core-search.json` have independently checked numeric outcomes; they are not an executable test suite. Direct C tests must annotate each exercised requirement. Go integration tests cover CLI requirements and the C/Go boundary.

## Interpretation checks

- Rank by computed distance then ASCII ID bytes; near-equal scores are not ties.
- Validate queries even when k is zero or the collection is empty.
- Reject zero cosine vectors; accept zero L2 and inner-product vectors.
- Convert float32 to float64 before arithmetic; finite float32 vectors of supported dimension produce finite scores.
- Negative inner product is a valid distance, not an error.
- Borrowed caller data cannot mutate stored state; failed operations preserve observable state and capacity.
- The 512 MiB payload limit is not a process RSS cap.
- The C library remains volatile. The Go CLI can opt into a local command journal; it is not remotely accessible.

## Later design boundaries

Durability and recovery are specified by the CLI and cluster designs. Approximate indexing still requires a selected recall and update-visibility contract. The fixed three-node cluster's membership, retries, consistency, security, and partial-failure behavior are specified by the cluster design; dynamic membership and shard movement are explicitly excluded.

## Verification gate

Tests first fail for the expected missing behavior. Before calling the milestone complete, run direct C tests (including sanitizers), Go integration tests, the fixture oracle, static annotation/ID coverage checks, and a named-hardware benchmark. Re-read the core and CLI requirements against the root design. No commit or push is part of this gate.
