# Wiki Changelog

Append-only log of all wiki operations.

<!-- BEGIN GENERATED WIKI LOG FRAGMENTS -->
## [2026-11-23T22:00:13Z] core search features and combination benchmark

**Action:** Added seven search feature switches to the C core (HNSW, INT8, BLOCKED, HYBRID, BATCH4, SIMD, PARTITION). Exact combinations stay bitwise equal to the reference search. A repeated benchmark measured all 96 valid combinations, and the default became `INT8+SIMD`.
**Pages updated:** architecture, gaps.
**Sources:** `engine/miltoast.h`, `engine/miltoast.c`, `engine/test_kernels.c`, `engine/test_features.c`, `engine/fuzz_diff.c`, `engine/test_load.c`, `engine/bench_combos.c`, `docs/intent/core/`, `docs/reports/feature-combinations.md`.
**Verification:** `make test` (kernel, feature, fuzz, and load tests), `go test -race ./...`, and `go vet ./...` passed.
**Limits:** One benchmark machine and one query thread. Collection options are not in the snapshot. The CLI and the cluster do not expose the new features.

## [2026-10-26T00:12:31Z] private core snapshot codec

**Action:** Implemented deterministic version-1 C snapshot encoding and decoding for collection schemas and binary32 record values. The decoder rejects unsupported, truncated, trailing, duplicate, and invalid state without returning partial databases.
**Pages updated:** architecture, gaps.
**Sources:** `engine/miltoast.c`, `engine/miltoast_snapshot.h`, `engine/test_snapshot.c`, `docs/intent/core/`.
**Verification:** The new C sanitizer test, `make test`, `go test -race ./...`, `go vet ./...`, and `git diff --check` passed.
**Limits:** This is the private core codec only; Raft snapshot envelopes, atomic disk persistence, and cluster recovery remain unimplemented.

## [2026-10-25T23:22:23Z] cluster design audit resolved

**Action:** Applied the approved design-audit resolutions: specified `miltoast serve` in the CLI intent, defined HTTP success bodies and strict JSON decoding, made threshold snapshots mandatory, constrained member IDs to DNS-safe labels, and required a locked owner-only data directory.
**Pages updated:** architecture, gaps.
**Sources:** `docs/intent/cluster/`, `docs/intent/cli/`, `docs/intent/core/`.
**Verification:** `git diff --check`, local Markdown links, and the JSON config example passed. No source code changed; the prior `make test` result remains valid.
**Limits:** No tests or implementation have been started; the HTTP/JSON seam is approved. The user requested compaction after these edits, but this session has no compaction tool.

## [2026-10-25T22:54:09Z] fixed-replica cluster design drafted

**Action:** Documented the selected fixed three-node full-replica topology and Go HTTP/JSON client interface. Added a cluster design and active EARS requirements for Raft, quorum behavior, retries, snapshots, and transport security; clarified that storage capacity does not scale with added replicas.
**Pages updated:** architecture, gaps, index.
**Sources:** `docs/high-level-design.md`, `docs/intent/cluster/`, `docs/intent/core/`, `docs/core-questionnaire.md`.
**Verification:** Existing `make test` passed; Go race tests passed; local Markdown links and `git diff --check` passed.
**Limits:** This is design-only. No cluster, snapshot codec, HTTP API, or Raft implementation exists; component-design review is pending. Idempotency records are retained for cluster lifetime and grow with distinct mutations; importing a CLI journal requires a separate migration tool.

## [2026-10-25T21:00:32Z] journal-backed CLI persistence

**Action:** Added opt-in `--db PATH` persistence for the Go CLI using a versioned, checksummed append-only command journal. Successful state changes are synchronized before their success output; recovery replays valid records and truncates an incomplete tail. Journal files are restricted to owner read/write and locked to one process.
**Pages updated:** architecture, gaps, index.
**Sources:** `cmd/miltoast/main.go`, `cmd/miltoast/journal.go`, `cmd/miltoast/main_test.go`, CLI design and specs, `README.md`.
**Verification:** `make test`, `go vet ./...`, and a two-process CLI restart smoke test passed.
**Limits:** The C library remains volatile. The append-only journal has no compaction or disk-usage ceiling; failed sync outcomes are explicitly uncertain. Changes are uncommitted and unpublished.

## [2026-10-25T02:34:25Z] in-memory core implementation

**Action:** Implemented the first in-memory exact-search milestone in C, with a local interactive Go CLI through cgo.
**Pages updated:** architecture, gaps, index.
**Sources:** engine/miltoast.h, engine/miltoast.c, cmd/miltoast/, Makefile, docs/intent/core/, docs/intent/cli/.
**Verification:** `make test`, `go vet ./...`, and `make bench` passed; the latter measured one 100,000-by-768 workload run on AMD Ryzen 5 3600.
**Limits:** No persistence, index, network server, or cluster behavior. No authorized commit or push yet.

## [2026-10-25T02:18:19Z] core draft

**Action:** Prepared provisional high-level and core designs, 37 candidate requirements, eight numeric fixtures, and a 15-question batch review.
**Pages updated:** architecture, gaps, index.
**Source:** docs/high-level-design.md, docs/intent/core/, docs/core-questionnaire.md, docs/core-review.md, tests/fixtures/core-search.json, AGENTS.md.
**Validation:** Requirement identifiers, local links, design pointers, question numbering, and all eight fixture outcomes passed structural and independent decimal-arithmetic checks.
**Limits:** No production engine or executable core tests exist. Fixture validation is not behavioral coverage. Proposed decisions remain unapproved.

## [2026-10-24T16:08:46Z] engineering setup

**Action:** Applied approved engineering-skills configuration and configured Full LID.
**Pages updated:** architecture, gaps, index.
**Source:** AGENTS.md, docs/agents/issue-tracker.md, docs/agents/triage-labels.md, docs/agents/domain.md, docs/high-level-design.md.
**Gaps remaining:** Full design approval, language and dependency decisions, and end-to-end wiki publication verification.

## [2026-10-24T15:46:19Z] bootstrap

**Action:** Initial wiki bootstrap from repository inspection.
**Pages created:** index, architecture, gaps, log.
**Gaps found:** Database design and implementation are absent; engineering configuration awaits review; QMD is unavailable; publication needs a published default branch.
**Source:** README.md, AGENTS.md, .llm-wiki/config.json, repository file inventory, and Git status.
<!-- END GENERATED WIKI LOG FRAGMENTS -->
