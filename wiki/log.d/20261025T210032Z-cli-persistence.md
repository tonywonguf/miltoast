## [2026-10-25T21:00:32Z] journal-backed CLI persistence

**Action:** Added opt-in `--db PATH` persistence for the Go CLI using a versioned, checksummed append-only command journal. Successful state changes are synchronized before their success output; recovery replays valid records and truncates an incomplete tail. Journal files are restricted to owner read/write and locked to one process.
**Pages updated:** architecture, gaps, index.
**Sources:** `cmd/miltoast/main.go`, `cmd/miltoast/journal.go`, `cmd/miltoast/main_test.go`, CLI design and specs, `README.md`.
**Verification:** `make test`, `go vet ./...`, and a two-process CLI restart smoke test passed.
**Limits:** The C library remains volatile. The append-only journal has no compaction or disk-usage ceiling; failed sync outcomes are explicitly uncertain. Changes are uncommitted and unpublished.
