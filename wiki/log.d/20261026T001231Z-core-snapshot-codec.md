## [2026-10-26T00:12:31Z] private core snapshot codec

**Action:** Implemented deterministic version-1 C snapshot encoding and decoding for collection schemas and binary32 record values. The decoder rejects unsupported, truncated, trailing, duplicate, and invalid state without returning partial databases.
**Pages updated:** architecture, gaps.
**Sources:** `engine/miltoast.c`, `engine/miltoast_snapshot.h`, `engine/test_snapshot.c`, `docs/intent/core/`.
**Verification:** The new C sanitizer test, `make test`, `go test -race ./...`, `go vet ./...`, and `git diff --check` passed.
**Limits:** This is the private core codec only; Raft snapshot envelopes, atomic disk persistence, and cluster recovery remain unimplemented.
