## [2026-10-25T22:54:09Z] fixed-replica cluster design drafted

**Action:** Documented the selected fixed three-node full-replica topology and Go HTTP/JSON client interface. Added a cluster design and active EARS requirements for Raft, quorum behavior, retries, snapshots, and transport security; clarified that storage capacity does not scale with added replicas.
**Pages updated:** architecture, gaps, index.
**Sources:** `docs/high-level-design.md`, `docs/intent/cluster/`, `docs/intent/core/`, `docs/core-questionnaire.md`.
**Verification:** Existing `make test` passed; Go race tests passed; local Markdown links and `git diff --check` passed.
**Limits:** This is design-only. No cluster, snapshot codec, HTTP API, or Raft implementation exists; component-design review is pending. Idempotency records are retained for cluster lifetime and grow with distinct mutations; importing a CLI journal requires a separate migration tool.
