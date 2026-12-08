# Extra test methods. Included by the main Makefile. See docs/testing/test-methods.md.

.PHONY: test-tap test-corpus lint-c test-matrix

# Engine tests under several build configs (see scripts/test-matrix.sh).
test-matrix:
	scripts/test-matrix.sh

# Banned C function lint. Set LINT_C_REPORT=1 to print hits and still exit 0.
lint-c:
	scripts/c-banned.sh

# TAP unit tests (engine/testlib). The "fail" run must exit 1 and print 5 "not ok" lines.
test-tap:
	nice -n 15 $(CC) $(CFLAGS) $(SAN) engine/miltoast.c engine/testlib/tap.c engine/testlib/test_tap_selftest.c -lm -pthread -o /tmp/miltoast-tap-test
	/tmp/miltoast-tap-test
	@if /tmp/miltoast-tap-test fail >/tmp/miltoast-tap-fail.out 2>/tmp/miltoast-tap-fail.err; then echo "tap selftest: failing run exited 0"; exit 1; fi
	@test "$$(rg -c '^not ok' /tmp/miltoast-tap-fail.out)" = 5 || { echo "tap selftest: expected 5 not ok lines"; exit 1; }
	@rg -q 'test_tap_selftest.c:[0-9]+' /tmp/miltoast-tap-fail.err || { echo "tap selftest: no file:line"; exit 1; }
	@echo "tap selftest: failure paths work"

# Replay the seed corpus through the diff fuzz harness (ASan and UBSan).
test-corpus:
	nice -n 15 $(CC) $(CFLAGS) $(SAN) -O1 -DMT_LIBFUZZER -DMT_CHECK_BOUNDS -include stdio.h engine/miltoast.c engine/oracle/ref.c engine/fuzz_diff.c engine/testlib/corpus_replay.c -lm -pthread -o /tmp/miltoast-corpus-replay
	/tmp/miltoast-corpus-replay tests/fuzz-corpus/diff

.PHONY: fuzz-cli go-unsafe-safety
# Random command lines from the help output. Options: make fuzz-cli CLI_SEED=7 CLI_SECONDS=60
CLI_SEED ?= 1
CLI_SECONDS ?= 60
fuzz-cli:
	scripts/cli-fuzz.sh -s $(CLI_SEED) -t $(CLI_SECONDS)

# Each unsafe use in Go needs a SAFETY comment. UNSAFE_REPORT=1 prints hits and still exits 0.
go-unsafe-safety:
	scripts/go-unsafe-safety.sh

.PHONY: test-methods
# All extra test methods. The lint steps run in report-only mode by default,
# because the engine and the Go bridge have known hits. Run: make test-methods STRICT=1
# to make the lint steps fail on a hit.
ifeq ($(STRICT),1)
LINT_ENV =
else
LINT_ENV = LINT_C_REPORT=1 UNSAFE_REPORT=1
endif
test-methods:
	$(MAKE) test-tap
	$(MAKE) test-corpus
	$(LINT_ENV) $(MAKE) lint-c
	$(MAKE) test-matrix
	$(LINT_ENV) $(MAKE) go-unsafe-safety
