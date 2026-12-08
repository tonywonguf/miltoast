# Miltoast

An in-memory exact-search vector database core, with a C library and a local Go CLI. This first milestone is **volatile**: exiting the process loses every collection and record. Durable storage, indexing, replication, and sharding require later designs and implementation.

## Run

Requires a C11 compiler, Go with cgo, and Make. No third-party packages.

```sh
make test
CGO_ENABLED=1 go run ./cmd/miltoast
# Or keep the CLI database across restarts:
CGO_ENABLED=1 go run ./cmd/miltoast --db ./miltoast.wal
```

Example interactive session:

```text
create examples 2 l2
insert examples a 1 0
insert examples b -1 0
search examples 2 0 0
get examples a
delete examples a
exit
```

Without `--db`, commands use an in-memory database and data is lost on exit. With `--db PATH`, the CLI replays and synchronizes a checksummed command journal so successful mutations survive restart; only one process may open a journal at a time. The journal is append-only and currently has no compaction, so repeated updates and deletes consume increasing disk space. The C library API remains in-memory only.

Commands use ASCII whitespace-separated tokens. `help` prints their forms. Output for search is one `ID DISTANCE` per row followed by `end`; errors go to stderr without closing the session. Vector values must be finite float32 numbers. Names and IDs contain 1–128 ASCII letters, digits, `_`, `-`, or `.`. Supported metrics: `l2` (squared L2), `cosine`, and `ip` (negative inner product); smaller distances rank first, with ID as a tie-breaker. See [the CLI design](docs/intent/cli/cli-design.md) for limits and data-lifetime semantics.

## C library

`engine/miltoast.h` is the standalone C API; `make libmiltoast.a` builds a static library. Link it with `-lm`. Call `mt_free` for the database, `mt_vector_free` for `mt_get` output, and `mt_results_free` for search results. Pass valid database handles and serialize operations on a handle. All input vectors are borrowed for the duration of a call; retained vectors are copied.

## Checks and direction

`make test` runs C tests with address/undefined-behavior sanitizers, allocation failure checks, a payload-boundary check, and Go CLI integration tests. `make bench` times insertion and one exact search over 100,000 vectors of dimension 768; it is not a latency guarantee.

The [high-level design](docs/high-level-design.md), [core design and requirements](docs/intent/core/), and [CLI design and requirements](docs/intent/cli/) govern current behavior. [Milestone boundaries](docs/core-questionnaire.md) separate the later work. The [review](docs/core-review.md) records edge cases and verification coverage. Project knowledge lives in [the wiki](wiki/index.md).
