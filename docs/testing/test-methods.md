# Test methods

This page lists the extra test targets of the repo. The old targets stay: `make test` and `make test-features`. Each new target comes from a method that a strong open source project uses.

Run all new targets with `make test-methods`. Run times are from one run on the dev PC.

| Target | What it proves | Run time | Idea from |
| --- | --- | --- | --- |
| `make test-tap` | The TAP test library works. A passing run prints `ok` lines and a plan. A failing run exits 1 and prints both values with file and line. It also holds one ported test (capacity). | 6 seconds | git/git `t/unit-tests/test-lib.h` |
| `make test-corpus` | Every file of `tests/fuzz-corpus/diff/` replays through the differential fuzz harness with ASan and UBSan. An empty corpus fails. | 6 seconds | grpc `fuzzer_corpus_test` |
| `make lint-c` | The engine has no banned C function (`strcpy`, `strcat`, `sprintf`, `vsprintf`, `gets`, `atoi`, `atol`, `atof`, `strtok`). A line may opt out with `/* banned-ok: REASON */`. | under 1 second | curl `checksrc` |
| `make test-matrix` | The engine tests pass under four build configs: `-O0` with ASan and UBSan, `-O2`, `-O2 -DNDEBUG` and clang with ASan and UBSan. The script skips clang when it is missing. | 2 minutes | duckdb `test/configs` |
| `make go-unsafe-safety` | Each use of package `unsafe` in Go has a `// SAFETY:` comment on the same line or in the comment block above. | under 1 second | TypeScript `customlint` `unsafesafety` |
| `make fuzz-cli` | Random command lines (real flags, fake flags, random values) never panic and never hang. The default run takes 60 seconds. Use `CLI_SEED` and `CLI_SECONDS` to change it. | 60 seconds | curl `randcurl.pl` |
| `go test ./...` | The Go fuzz tests run their seed inputs as normal tests: `FuzzRunSession`, `FuzzParseArgs` and `FuzzJournalReplay` in `cmd/miltoast/parsers_fuzz_test.go`. | a few seconds | prometheus `util/fuzzing` |
| `make test-methods` | Runs `test-tap`, `test-corpus`, `lint-c`, `test-matrix` and `go-unsafe-safety`. | 2 minutes | none |

## Notes

- The lint steps print their hits and exit 0 inside `make test-methods`. Run `make test-methods STRICT=1` to make them fail on a hit. Run `make lint-c` or `make go-unsafe-safety` alone to fail on a hit.
- A Go fuzz run for 20 seconds: `go test -run='^$' -fuzz=FuzzRunSession -fuzztime=20s ./cmd/miltoast`.
- The load test is slow under sanitizers. `test-matrix` runs it only in the `-O2` config.
- The capacity test uses 512 MB. `test-matrix` skips it in the sanitizer configs.
- Fuzz rules and the crash workflow are in `docs/testing/fuzzing.md`.
- Crash inputs that are not fixed yet go to `tests/fuzz-crashers/`.
