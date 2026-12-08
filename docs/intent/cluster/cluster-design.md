---
parent: high-level-design
prefix: CLUSTER
---

# Fixed Three-Node Cluster

Status: component design approved. Cluster code and tests remain unimplemented.

## Context and Design Philosophy

The cluster exposes Miltoast to applications over HTTP/JSON while preserving the standalone C library. It prioritizes correct, durable results and explicit failure over availability without quorum. The selected topology has exactly three fixed members; each member stores the complete database. It tolerates one unavailable member but does not scale storage by adding replicas.

## Topology and Membership

A cluster configuration names exactly three unique node IDs and HTTPS peer URLs. Node IDs are 1–63 lowercase ASCII letters, digits, or hyphens, beginning and ending with a letter or digit; this makes each ID a valid certificate DNS name. Peer URLs are unique. Each node has a persistent local log and a C engine reconstructed from committed commands. The canonical member list (sorted node IDs and peer URLs) is identical on all nodes; local node ID, data directory, and listener addresses are node-specific. The SHA-256 of the canonical member list identifies the cluster; peers reject a different identity. Membership changes, shard placement, and shard movement are outside this design.

Raft coordinates the fixed members. A leader is elected by one vote per member per term. Terms, votes, and log entries are synchronized to local storage before a node acknowledges them. The leader commits an entry only after it is present on a majority (two of three) and the Raft commit rule is satisfied. The leader applies committed entries to the C state machine in order. Followers apply the same committed prefix before serving any data request. A member that cannot apply a committed entry becomes unready and serves no data until it successfully rebuilds from its snapshot and committed log. A restarted node catches up from the current leader before becoming ready.

## Node Startup

Start each process with `miltoast serve --config PATH`. The JSON config contains `node_id`, `data_dir`, `peer_listen`, optional `client_listen`, `members` (three `{id, peer_url}` entries), `peer_tls` (`cert_file`, `key_file`, `ca_file`), optional `client_tls` (`cert_file`, `key_file`), and optional `client_token_file`. `client_tls` and `client_token_file` are required when `client_listen` is non-loopback. The canonical member list and its derived cluster identity are identical on every node; local node ID, data directory, and listener addresses are node-specific. The server rejects malformed or inconsistent configuration before listening. A fresh three-node cluster starts empty and elects its initial leader; it does not import a single-node journal automatically.

Example:

```json
{
  "node_id": "n1",
  "data_dir": "/var/lib/miltoast/n1",
  "peer_listen": "0.0.0.0:9400",
  "client_listen": "127.0.0.1:8400",
  "members": [
    {"id": "n1", "peer_url": "https://n1:9400"},
    {"id": "n2", "peer_url": "https://n2:9400"},
    {"id": "n3", "peer_url": "https://n3:9400"}
  ],
  "peer_tls": {"cert_file": "peer.crt", "key_file": "peer.key", "ca_file": "cluster-ca.crt"}
}
```

The client listener defaults to `127.0.0.1`; peer URLs use HTTPS. The data directory is created with mode `0700`, locked exclusively by one process, and rejected at startup if an existing directory grants group or other access. Config, token, and private-key files must be owner-readable only; the bearer-token file contains one token line. A client may direct requests to any member; data requests are forwarded to the elected leader.

## Client Interface

The Go process exposes a versioned JSON API:

| Operation | Method and path | Request | Success |
| --- | --- | --- | --- |
| Create collection | `POST /v1/collections` | `{"name":"...","dimension":N,"metric":"l2|cosine|ip"}` | `201 {"ok":true}` |
| Insert record | `POST /v1/collections/{name}/records` | `{"id":"...","vector":[...]}` | `201 {"ok":true}` |
| Replace record | `PUT /v1/collections/{name}/records/{id}` | `{"vector":[...]}` | `200 {"ok":true}` |
| Get record | `GET /v1/collections/{name}/records/{id}` | none | `200 {"id":"...","vector":[...]}` |
| Delete record | `DELETE /v1/collections/{name}/records/{id}` | none | `200 {"deleted":true|false}` |
| Search | `POST /v1/collections/{name}/search` | `{"query":[...],"k":N}` | `200 {"hits":[{"id":"...","distance":D}]}` |

Mutations require an `Idempotency-Key` header containing 1–128 ASCII letters, digits, `_`, `-`, or `.`. The request digest is SHA-256 over the HTTP method, normalized path, and canonical JSON decoded into the endpoint's typed request. Repeating a key with the same digest returns the original result; reusing it with a different digest returns `409`. The key and outcome are committed with the mutation so a retry after leader change is safe. Keys and outcomes are retained in snapshots for the lifetime of the cluster; this metadata grows with the number of distinct mutation keys.

A node receiving any client data request forwards it to the current leader over the authenticated peer channel; if it cannot identify a reachable leader with quorum, it returns `503 quorum_unavailable`. Syntactically valid mutations with a valid idempotency key are Raft entries, including requests whose deterministic C operation returns a domain error; their result is committed with the key. A write succeeds only after a majority has durably stored it and the leader has applied the committed result. A request timeout is an unknown outcome; clients retry with the same idempotency key.

Reads and searches are served by the leader after it confirms current leadership with a majority and waits for its applied index to reach the confirmed commit index. A stale leader or a cluster without a majority returns `503 quorum_unavailable`. Each search scores the complete local dataset; there is no shard fan-out or partial result mode. Result ordering and validation remain those of the core API.

Every request requires `Content-Type: application/json` when it has a body. The decoder rejects invalid JSON, unknown fields, and trailing values before proposing a mutation. Every response uses JSON. Errors have `{"code":"...","message":"..."}`. Invalid request shape or core validation maps to `400`; a missing collection, or a missing record for get/replace, maps to `404`; duplicate collection/record and idempotency conflicts map to `409`; capacity exhaustion maps to `507`; oversized bodies map to `413`; quorum/leadership unavailability maps to `503`; unexpected internal failure maps to `500`. Deleting a missing record preserves the core API's `200 {"deleted":false}` result. Messages never include credentials or peer certificate data. The maximum request body is 1 MiB.

## Storage and Recovery

Each node persists Raft term/vote state and a checksummed append-only log. The node synchronizes log entries before acknowledging replication. Recovery validates the header and every complete entry; a partial tail may be truncated, while a corrupt complete entry prevents the node from becoming ready. Only the committed prefix is applied to the C engine.

Committed snapshots bound Raft log growth. When a node's committed log reaches 10,000 entries or 64 MiB, whichever occurs first, it shall snapshot the full committed database state, last included index and term, and all idempotency results before truncating covered entries. A private C snapshot codec serializes and validates collections and records without changing the public C ABI. The Go snapshot envelope includes the codec version, cluster identity, consensus position, and checksum. A node writes and synchronizes a temporary snapshot, atomically renames it, synchronizes the parent directory, and only then truncates covered log entries. A snapshot is never installed or advertised before checksum and state validation succeed.

## Security and Resource Limits

The client listener binds to loopback by default. A non-loopback client listener requires TLS and a configured bearer token. Peer traffic uses mutual TLS with operator-provided certificates and a configured CA; plaintext peer traffic is rejected. In addition to chain validation, a peer certificate must contain a DNS SAN exactly matching the configured node ID. Configuration, bearer-token, and private-key files must be owner-readable only. Error responses do not include tokens or certificate material.

The C core's existing collection, record, vector, and `k` limits apply on every replica. Each HTTP body is bounded before JSON decoding. The cluster reports explicit capacity errors; it does not silently evict records. This design does not claim a hard process-RSS limit.

## Decisions & Alternatives

| Decision | Chosen | Alternatives Considered | Rationale |
| --- | --- | --- | --- |
| Replica placement | Every node stores the complete database | Expandable shards with a replication factor | The selected fixed three-node topology gives a simple two-of-three failure contract; it does not add storage capacity. |
| Consensus | Fixed-membership Raft | Static primary; multi-leader writes | Leader election and a committed log preserve one ordered state machine while tolerating one unavailable member; static primary would not survive loss of the primary. |
| Client interface | Versioned HTTP/JSON in Go | Networked C client API | Uses the existing orchestration language and standard library without changing the standalone C ABI. |
| Read contract | Linearizable reads through a quorum-confirmed leader | Stale follower reads | Prevents a successful write from disappearing from a subsequent read after failover. |
| Retry contract | Durable idempotency key for every mutation | At-most-once best effort; caller reconciliation | A timeout may follow a committed write; a durable key lets the same request be retried without duplicating its effect. |
| Membership | Exactly three configured members; immutable after bootstrap | Dynamic add/remove and rebalancing | Keeps the first cluster protocol within a fixed voting configuration; reconfiguration requires a separate design. |
| Listener security | Loopback client default, TLS for remote clients, mutual TLS for peers | Unauthenticated plaintext | Prevents accidental exposure of an unauthenticated database and protects inter-node state. |

## Open Questions & Future Decisions

- Online membership changes, shard movement, and storage-capacity scale-out need a separate design.
- Importing an existing single-node CLI journal into a cluster requires an explicit migration tool; cluster bootstrap never performs an implicit import.
- Hard process-memory limits, client authorization beyond a shared bearer token, certificate rotation, and multi-tenant isolation are not provided.
- Approximate search remains an optional core optimization and must meet the exact-search recall and update-visibility requirements before it is enabled by default.

## References

- [High-level design](../../high-level-design.md)
- [Cluster requirements](cluster-specs.md)
- [Core design](../core/core-design.md)
- [CLI design](../cli/cli-design.md)
- [Milestone boundaries](../../core-questionnaire.md)
