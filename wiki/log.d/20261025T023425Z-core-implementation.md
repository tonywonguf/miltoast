## [2026-10-25T02:34:25Z] in-memory core implementation

**Action:** Implemented the first in-memory exact-search milestone in C, with a local interactive Go CLI through cgo.
**Pages updated:** architecture, gaps, index.
**Sources:** engine/miltoast.h, engine/miltoast.c, cmd/miltoast/, Makefile, docs/intent/core/, docs/intent/cli/.
**Verification:** `make test`, `go vet ./...`, and `make bench` passed; the latter measured one 100,000-by-768 workload run on AMD Ryzen 5 3600.
**Limits:** No persistence, index, network server, or cluster behavior. No authorized commit or push yet.
