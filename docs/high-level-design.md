# High-Level Design: Miltoast

Status: the in-memory core is approved. The selected distributed target is a fixed three-node full-replica cluster with a Go HTTP/JSON client interface.

## Problem

Applications with externally generated vector representations need to retain records and retrieve nearby vectors. A database must make record identity, search semantics, visibility, and failure behavior explicit as data grows beyond a single node.

## Approach

Implement the database core directly, starting with an exact single-node reference engine. Establish correctness before durable storage, approximate indexing, and replication. The exact engine remains the correctness oracle for later optimizations.

Development sequence:

1. In-memory collections, record mutations, and deterministic exact top-k search.
2. Durable single-node storage with restart and crash-recovery tests.
3. Approximate indexing evaluated against exact search.
4. A fixed three-node cluster with full replicas, quorum writes, and a versioned HTTP/JSON interface.

The selected cluster favors availability and consistent reads over storage scale-out: all three nodes store the complete database. Adding nodes, changing membership, or moving shards is not supported.

## Target Users

Initial users are application developers supplying their own dense embeddings through a C library and a local interactive Go CLI. Server operators become a supported audience only when deployment, resource limits, and security contracts exist.

## Goals

- Provide explicit, testable collection and mutation semantics.
- Return exact nearest-neighbor results before introducing recall tradeoffs.
- Preserve acknowledged writes across supported failures once durability is introduced.
- Keep acknowledged mutations durable and available through any one node failure in the fixed three-node cluster; fail explicitly when a quorum is unavailable.
- Serve complete searches from a current replica. Full replication does not increase storage capacity as nodes are added.

## Non-Goals

Initial core-stage exclusions: embedding generation, sparse or binary vectors, multiple vector fields, SQL, scalar filtering, persistence, and cluster operation. These are milestone boundaries rather than permanent product exclusions. The in-memory core must be labeled volatile wherever data-lifetime expectations are exposed. The selected distributed milestone excludes dynamic membership, shard movement, and storage-capacity scale-out.

## Tenets

In priority order:

- Predictable correctness over peak throughput.
- Explicit failure over silently incomplete results.
- One working core over independently deployable components before measured need.

## System Design

```mermaid
flowchart LR
    Client[HTTP/JSON client] --> Cluster[Go cluster node]
    Cluster --> Consensus[Fixed three-node quorum consensus]
    Consensus --> Replica1[Go Raft log + C engine]
    Consensus --> Replica2[Go Raft log + C engine]
    Consensus --> Replica3[Go Raft log + C engine]
    Replica1 -. exact-search oracle .-> Index1[Optional approximate index]
    Replica2 -. exact-search oracle .-> Index2[Optional approximate index]
    Replica3 -. exact-search oracle .-> Index3[Optional approximate index]
    CLI[Local Go CLI] --> Core[C in-memory engine]
    Caller[C library caller] --> Core
```

The C engine owns collection identity, validation, mutation semantics, and local search. Go owns the HTTP/JSON adapter, fixed-membership consensus, and durable replica log. Every node stores the complete database. A node may serve reads only after a quorum read barrier confirms its applied state is current; writes commit only after a majority has synchronized the entry. The local C API remains volatile and independent.

### Shared vocabulary

- **Collection:** named set of records with a fixed vector dimension and distance metric.
- **Record:** collection-local ID paired with one dense vector.
- **Exact search:** scoring every visible record using the specified metric, without an approximate candidate stage; this is floating-point computation, not symbolic real arithmetic.
- **Distance:** a finite numeric ordering value where smaller is better, including negative inner product when that metric is selected.
- **Replica:** one node's complete copy of database state and committed mutation history.
- **Quorum:** two of the three configured replicas, the minimum set required to commit a mutation or authorize a linearizable read.

## Key Design Decisions

| Decision | Status | Alternatives | Rationale |
| --- | --- | --- | --- |
| Core before distribution | Approved | Distributed-first skeleton | Isolate search and storage correctness from network and coordination failures. |
| C engine, Go orchestration | Approved | One-language engine | The engine owns memory and database logic; Go hosts the CLI and later orchestration. Crossing the FFI per operation keeps ownership explicit. |
| No third-party libraries | Approved | Utility dependencies | Database algorithms and data structures are locally implemented; Go and C standard libraries and toolchains are allowed. |
| C library and local Go CLI first | Approved | HTTP service immediately | Exercise core behavior without premature deployment, authentication, and compatibility contracts. |
| Volatile exact core first | Approved | Durable core in first deliverable | Establish an exact reference before crash-recovery machinery. The volatile stage must never claim persistence. |
| Serialized calls | Approved | Concurrent operations | Eliminate ordering ambiguity in the first correctness reference. |
| Distributed topology | Approved | Expandable shard placement with replication | Three fixed members each store the full database; one-node failure tolerance does not increase storage capacity as nodes are added. |
| Client interface | Approved | Networked C client API | Versioned HTTP/JSON is implemented by Go and leaves the standalone C ABI unchanged. |

## Success Metrics

For the core: all approved requirements have passing annotated tests; exact search agrees with an independently written exhaustive oracle; invalid operations leave logical state unchanged; ties produce repeatable ordering; accepted inputs never produce non-finite distances. Approximate search is measured against exact search using a named recall@k target and update-visibility tests.

Measurement dataset: 100,000 vectors of dimension 768 (307,200,000 bytes of float32 payload, excluding IDs, indexes, and runtime overhead). Record latency and memory on named hardware; no latency service-level objective is claimed. Small fixtures and randomized cases run separately from this larger benchmark.

Durability success requires fault injection proving the acknowledgment boundary and corruption handling. Cluster success requires tests showing committed writes survive restart, any one-node failure preserves service, no-quorum operations fail explicitly, retries do not duplicate mutations, and searches are served only from a current complete replica. The fixed topology does not claim storage-capacity scale-out.

## Open Decisions and References

- [Milestone boundaries](core-questionnaire.md) — resolved core choices and later-stage decisions.
- [Core design](intent/core/core-design.md) and [core requirements](intent/core/core-specs.md) — exact in-memory engine.
- [Cluster design](intent/cluster/cluster-design.md) and [cluster requirements](intent/cluster/cluster-specs.md) — fixed-replica distributed contract.
- [Core review](core-review.md) — edge cases, coverage, and remaining gates.
