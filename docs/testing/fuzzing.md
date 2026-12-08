# Fuzzing rules

These rules come from the ghostty, nlohmann/json and grpc projects. They apply to every fuzz harness in this repo.

## Harness

- A harness reads its input from stdin or from one buffer. It does not read command-line paths.
- The C harness is `engine/fuzz_diff.c`. Build it with `-DMT_LIBFUZZER` to get `LLVMFuzzerTestOneInput`.
- A harness never uses the clock, the network or global random state. The input bytes decide everything.
- A harness aborts on a failed check. It never hides a failure.

## AFL

- A buffer harness needs stdin. Run AFL without `@@`.
- Use `@@` only for a harness that opens a file path itself.

## Corpus

- The seed corpus lives in `tests/fuzz-corpus/NAME/`. For the engine, NAME is `diff`.
- Name each file `NN-SHORT-WORD.bin`. The number keeps the replay order stable. Use lowercase letters and dashes.
- Generate seeds with a script that has a fixed seed. `scripts/gen-fuzz-corpus.sh` does this.
- Keep the seed corpus small. The limit is 20 KB in total.
- `make test-corpus` replays the whole corpus with ASan and UBSan. It fails if the folder is empty.

## Crashes

- Each crash becomes a corpus file. Copy the crash input into the corpus with a name that says what it broke.
- Each crash also gets a regression test. The test runs on every `make test`.
- Fix the code, then keep the file in the corpus forever.
- `scripts/fuzz-replay-crashes.sh CRASH_DIR` replays a folder of crash files. It exits non-zero if any input still crashes.
- Go fuzz crashes that are not fixed yet go to `tests/fuzz-crashers/`. Go writes new failing inputs to `testdata/fuzz/FuzzName/` of the package. Move them to the fixed folder only after the fix.
