# Gaps

TLDR: The C engine and local CLI journal are implemented; the selected distributed design is documented but its code and tests remain gaps.

## Database

- The C library remains volatile. The Go CLI's journal-backed mode is durable for synchronized commands but has no compaction or disk-usage ceiling; a long-running workload can exhaust disk space.
- The private C snapshot codec is implemented and tested. The fixed three-node cluster, Raft consensus, HTTP/JSON service, peer TLS, durable Raft snapshots/recovery, and failover are specified in `docs/intent/cluster/` but unimplemented; active CLUSTER requirements have no passing implementation tests yet.
- HNSW approximate indexing is implemented in the core, but collection options are not in the snapshot, the CLI and cluster do not expose hybrid search, and HNSW recall on large clustered fuzz data is below exact. Metadata filtering, concurrent access, batched query APIs, and dynamic membership/storage scale-out remain unimplemented or deferred.
- The payload ceiling is not an overall process-memory ceiling. C operations require a valid handle and serialized caller access.
- Allocation-failure injection covers insert and replace, not every possible allocation point. Address/undefined-behavior sanitizers are not a proof of memory safety.
- The combination benchmark uses one machine, one query thread, and data sets of at most 100,000 records. The older `make bench` is one local run without latency variance, network overhead, concurrent load, or long-running soak tests.

## Tooling

- QMD is not installed; wiki search uses `rg` without semantic indexing.

See [[architecture]] for the current implementation, [the cluster design](../docs/intent/cluster/cluster-design.md) for the proposed distributed contract, and [the milestone boundaries](../docs/core-questionnaire.md) for current intent.
