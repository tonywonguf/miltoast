# Cluster Requirements

Active-gap requirements for the approved [fixed three-node cluster design](cluster-design.md), prefix `CLUSTER`. A requirement becomes implemented only when its behavior has a passing test annotated with its ID.

## Bootstrap and Membership

- [ ] **CLUSTER-001**: When a node loads cluster configuration, it shall require exactly three unique DNS-safe member IDs and unique HTTPS peer URLs, with one local member ID present in that list.
- [ ] **CLUSTER-002**: When a member starts with a cluster configuration, it shall identify the cluster by the canonical fixed member list and reject messages from a different configuration.
- [ ] **CLUSTER-003**: Every ready cluster member shall maintain the complete committed database state.
- [ ] **CLUSTER-004**: If a cluster has fewer than two reachable members, then each data read or mutation shall fail with `503 quorum_unavailable`.
- [ ] **CLUSTER-005**: When one member is unavailable, the remaining two members shall continue accepting valid reads and mutations after a single leader is elected or retained.
- [ ] **CLUSTER-006**: A cluster node shall not serve data requests until it has applied the leader-confirmed committed log prefix.

## Replication and Durability

- [ ] **CLUSTER-007**: When a member stores a Raft term, vote, or log entry, it shall synchronize that state before acknowledging it to another member.
- [ ] **CLUSTER-008**: When the leader commits a client mutation, the mutation shall be durably present on a majority of the three members and applied to the leader's C engine before success is returned.
- [ ] **CLUSTER-009**: When a node restarts with a valid log, it shall recover the committed state before accepting client data requests.
- [ ] **CLUSTER-010**: If a node's persistent log contains an incomplete final frame, then recovery shall truncate that frame without discarding earlier committed entries.
- [ ] **CLUSTER-011**: If a node's persistent log contains a corrupt complete frame or unsupported format, then the node shall fail readiness without silently discarding committed data.
- [ ] **CLUSTER-012**: When a recovered member is behind the leader's committed index, it shall catch up before becoming ready to serve reads.
- [ ] **CLUSTER-013**: When a member installs a database snapshot, it shall validate and synchronize the snapshot before discarding log entries covered by that snapshot.

## HTTP/JSON Client Contract

- [ ] **CLUSTER-014**: When an HTTP/JSON client creates a collection, the Go adapter shall apply the equivalent C core operation and return its documented result or error.
- [ ] **CLUSTER-015**: When an HTTP/JSON client inserts a record, the Go adapter shall apply the equivalent C core operation and return its documented result or error.
- [ ] **CLUSTER-016**: When an HTTP/JSON client replaces a record, the Go adapter shall apply the equivalent C core operation and return its documented result or error.
- [ ] **CLUSTER-017**: When an HTTP/JSON client reads a record, the Go adapter shall apply the equivalent C core operation and return its documented result or error.
- [ ] **CLUSTER-018**: When an HTTP/JSON client deletes a record, the Go adapter shall apply the equivalent C core operation and return its documented result or error.
- [ ] **CLUSTER-019**: When an HTTP/JSON client searches a collection, the Go adapter shall apply the equivalent C core operation and return its documented result or error.
- [ ] **CLUSTER-020**: When a client sends a data request to a non-leader member, that member shall forward the request to the leader without applying a mutation locally.
- [ ] **CLUSTER-021**: When a client reads a record or searches a collection, the serving leader shall confirm current leadership with a majority and serve only state through the confirmed commit index.
- [ ] **CLUSTER-022**: When a client sends a valid `Idempotency-Key` with a mutation, the cluster shall persist the key, request digest, and original result with the committed mutation.
- [ ] **CLUSTER-023**: When a client retries a mutation with the same idempotency key and same request, the cluster shall return the original result without applying a second mutation.
- [ ] **CLUSTER-024**: If a client reuses an idempotency key for a different request, then the cluster shall return `409` without applying the second request.
- [ ] **CLUSTER-025**: When an HTTP request body exceeds 1 MiB, the server shall reject it before decoding or applying the request.
- [ ] **CLUSTER-026**: When a search succeeds, the response shall contain the complete ordered result from the current full replica and shall not represent a partial-shard result.

## Security and Configuration

- [ ] **CLUSTER-027**: When a client listener is not explicitly configured, the server shall bind it only to loopback.
- [ ] **CLUSTER-028**: If a client listener binds to a non-loopback address, then the server shall require TLS and a configured bearer token.
- [ ] **CLUSTER-029**: When a node communicates with a peer, the connection shall use mutual TLS and reject certificates outside the configured CA or without a DNS subject alternative name exactly matching the configured peer ID.
- [ ] **CLUSTER-030**: If a cluster node cannot establish quorum or confirm leadership, then it shall return an explicit unavailable error rather than serving stale data.
- [ ] **CLUSTER-031**: When a node starts with `miltoast serve --config PATH` and valid configuration, it shall load the named local member and fixed peer list before opening listeners.
- [ ] **CLUSTER-032**: If cluster configuration is malformed, lacks the local member, or disagrees with the fixed three-member list, then the node shall fail startup before opening listeners.
- [ ] **CLUSTER-033**: When a cluster configuration, bearer-token, or private-key file is loaded, the server shall reject files readable by group or other users.
- [ ] **CLUSTER-034**: If a mutation's `Idempotency-Key` is missing or does not match the specified 1–128 ASCII-character pattern, then the server shall reject it with `400` before proposing a Raft entry.
- [ ] **CLUSTER-035**: When the server returns an error, it shall use the JSON error envelope and HTTP status mapping defined in the cluster design.
- [ ] **CLUSTER-036**: When a committed snapshot is created, it shall preserve the idempotency keys, request digests, and original results from committed mutations.
- [ ] **CLUSTER-037**: When the Raft log reaches 10,000 committed entries or 64 MiB, the node shall create a committed snapshot before truncating covered log entries.
- [ ] **CLUSTER-038**: If a member cannot apply a committed entry, then it shall become unready and serve no data until it rebuilds successfully from its snapshot and committed log.
- [ ] **CLUSTER-039**: When an endpoint expects a JSON body, if `Content-Type` is not `application/json`, or the body is invalid JSON, has unknown fields, or contains trailing JSON values, then the server shall reject it with `400` before invoking the C engine or proposing a mutation.
- [ ] **CLUSTER-040**: When a node opens its data directory, it shall acquire an exclusive process lock and fail startup if another process holds that lock.
- [ ] **CLUSTER-041**: When a node creates its data directory, it shall restrict permissions to owner read/write/execute; if an existing directory grants group or other access, it shall fail startup.
