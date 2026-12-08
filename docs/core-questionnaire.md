# Milestone Boundaries

The [high-level design](high-level-design.md) and component designs contain current intent. This page tracks later-stage decisions that have not yet been specified; it does not override those designs.

## First milestone

Implement an in-memory exact-search C library and a local Go CLI through cgo. Use only C and Go standard libraries, runtimes, and build tools. Implement database data structures and algorithms locally. Prioritize correctness. The benchmark workload is 100,000 dense float32 vectors of 768 dimensions. Exact metrics are squared L2, cosine distance, and negative inner product. Serialized operations and IDs-only records are sufficient. Use the limits and mutation semantics in [the core design](intent/core/core-design.md). The repository remains private; creating a repository, changing its visibility, and changing its license require explicit approval. Commits and pushes to the configured existing upstream follow the project's publishing instructions.

The initial core milestone used a consolidated failing-tests-then-code pass. Later LID milestones pause at phase boundaries unless the task owner explicitly authorizes a consolidated cadence for that named milestone.

## Subsequent milestones

- Durable storage: acknowledge only after recovery data is synchronized; report corruption instead of silently losing data. Specify recovery format and fault model before implementing.
- Indexing: measure recall and update visibility against exact search before selecting an approximate algorithm.
- Distribution (selected): exactly three fixed members, each storing a full copy. A two-node quorum is required for linearizable reads and committed writes; requests fail explicitly without quorum. Applications use a versioned Go HTTP/JSON interface. Membership changes, shard movement, and storage-capacity scale-out are not supported; full replication favors availability over capacity growth.
- Metadata, filtering, bulk operations, remote access without configured transport security, and hard process-memory limits are outside the first distributed milestone.
