---
parent: high-level-design
prefix: CLI
---

# Miltoast Go CLI

## Context and Design Philosophy

The `miltoast` executable provides a local interactive shell and a cluster server mode. The shell uses the C engine through cgo and owns no database algorithms. Its data lives only until process exit unless `--db` is enabled. Server mode delegates cluster behavior to the [cluster component](../cluster/cluster-design.md). The C library remains directly usable independently of Go.

## Interface

The command stream is newline-delimited UTF-8 from standard input; each command is ASCII tokens separated by whitespace. IDs and collection names never contain whitespace. Commands are case-sensitive:

| Command | Form | Output |
| --- | --- | --- |
| create | `create NAME DIMENSION l2\|cosine\|ip` | `ok` |
| insert/replace | `insert NAME ID COMPONENT...` or `replace NAME ID COMPONENT...` | `ok` |
| get | `get NAME ID` | components on one line |
| delete | `delete NAME ID` | `true` or `false` |
| search | `search NAME K COMPONENT...` | one `ID DISTANCE` per row, followed by `end` |
| help | `help` | command summary |
| exit | `exit` | terminates shell |

When the interactive shell starts without `--db`, print `volatile: data is lost when this process exits` to stderr. No prompts when input is piped; a terminal may use the same line protocol. Decimal components parse to finite float32 values; syntax errors, out-of-range values, missing fields, and unsupported commands print `error: ...` to stderr, without ending the session. Engine errors print `error: CODE`. A malformed input line must not mutate state. A clean EOF exits normally. The CLI limits each line to 1 MiB and reports an oversized line before continuing; a read error exits nonzero. Component formatting round-trips float32, distances are printed as float64.

For a single process the Go wrapper owns one database pointer and passes complete operations across cgo. Strings and vector arrays are borrowed during a call; the C engine copies anything retained. Results are freed with the C API; Go never calls C `free` on engine-owned values. Serialized calls ensure no Go goroutine enters C concurrently on that handle.

## Persistent CLI Sessions

The local CLI may opt into a file-backed session with `--db PATH`; without the flag, it remains volatile. The C library API remains volatile and independent of this adapter behavior.

Persistent mode stores successful state-changing CLI commands in a versioned append-only journal. Each frame contains a command length, CRC-32 checksum, and the canonical ASCII command. The process takes an exclusive advisory lock on the journal for its lifetime. Journal files are restricted to owner read/write permissions when opened; new files are created with those permissions. On startup, the CLI replays complete valid frames in order before accepting input.

Each state-changing command is applied to the in-memory core, journaled, and synchronized before its success output is released. If journaling or synchronization fails after an in-memory change, the CLI emits no success output and exits unsuccessfully; the command's post-restart outcome is unspecified because the write may have reached storage despite the reported sync failure. Read-only commands and no-op deletes are not journaled.

A partial final frame is treated as an interrupted append and truncated to the last complete frame. A bad header, invalid frame length, checksum mismatch, or command that cannot be replayed causes startup to fail without silently discarding the journal. The journal is append-only in this milestone; compaction and a hard disk-usage limit are not provided.

## Cluster Server Mode

`miltoast serve --config PATH` starts the cluster server using the node configuration defined by the cluster design. This mode does not read interactive commands or use `--db`; invalid or conflicting arguments fail before any listener opens. Server startup and HTTP behavior are owned by the cluster component.

## Decisions & Alternatives

| Decision | Chosen | Alternatives Considered | Rationale |
| --- | --- | --- | --- |
| One line per command | Whitespace-delimited ASCII tokens | JSON commands; binary protocol | No external parser and readable local interaction. |
| Persistence boundary | Opt-in Go CLI journal; C API remains volatile | Persistence in the C core; external snapshot calls | Keeps the existing C API and its ownership contract unchanged while adding a durable local path. |
| Journal format | Versioned checksummed command frames, synchronized per mutation | Rewrite full database snapshot per mutation | Append cost is proportional to the command rather than total stored vectors; exact command replay reuses core validation. |
| Errors | stderr and continue | Exit after every error | Interactive correction without resetting volatile state. |
| cgo calls | One engine operation per call | One call per component | Keep FFI crossings bounded and ownership visible. |
| Server entry point | `miltoast serve --config PATH` subcommand | Separate server binary | Reuse the existing Go executable and CLI deployment surface. |

## Open Questions & Future Decisions

The local CLI journal has no compaction or disk-usage ceiling; long-running workloads with repeated replacements and deletes can consume unbounded disk space. The C library remains volatile. Cluster protocol, persistence, and authentication are specified by the cluster design; the CLI does not implement a separate network protocol.

## References

- [Root design](../../high-level-design.md)
- [CLI requirements](cli-specs.md)
- [Core design](../core/core-design.md)
- [Cluster design](../cluster/cluster-design.md)
