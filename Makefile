CC ?= cc
CFLAGS = -std=c11 -Wall -Wextra -Werror -pedantic

ENGINE_SRC = engine/miltoast.c engine/miltoast.h engine/mt_kernels.c engine/mt_flat.c engine/mt_hnsw.c engine/mt_hybrid.c
SAN = -g -fsanitize=address,undefined -fno-omit-frame-pointer

.PHONY: symbols test test-features fuzz fuzz-libfuzzer fuzz-snapshot bench bench-combos clean

libmiltoast.a: $(ENGINE_SRC)
	$(CC) $(CFLAGS) -O2 -c engine/miltoast.c -o miltoast.o
	ar rcs $@ miltoast.o
	rm miltoast.o

symbols: libmiltoast.a
	sh scripts/check-symbols.sh libmiltoast.a

test: symbols
	$(CC) $(CFLAGS) -g -fsanitize=address,undefined -fno-omit-frame-pointer engine/miltoast.c engine/test_miltoast.c -lm -pthread -o /tmp/miltoast-engine-test
	/tmp/miltoast-engine-test
	$(CC) $(CFLAGS) -g -fsanitize=address,undefined -fno-omit-frame-pointer engine/miltoast.c engine/test_alloc.c -Wl,--wrap=malloc -lm -pthread -o /tmp/miltoast-alloc-test
	/tmp/miltoast-alloc-test
	$(CC) $(CFLAGS) -O2 engine/miltoast.c engine/test_capacity.c -lm -pthread -o /tmp/miltoast-capacity-test
	/tmp/miltoast-capacity-test
	$(CC) $(CFLAGS) -g -fsanitize=address,undefined -fno-omit-frame-pointer engine/miltoast.c engine/test_snapshot.c -lm -pthread -o /tmp/miltoast-snapshot-test
	/tmp/miltoast-snapshot-test
	$(MAKE) test-features
	CGO_ENABLED=1 go test ./...
	CGO_ENABLED=1 go vet ./...

# Tests of the search feature switches (core design, section "Search features").
test-features:
	$(CC) $(CFLAGS) $(SAN) engine/test_kernels.c -lm -pthread -o /tmp/miltoast-kernels-test
	/tmp/miltoast-kernels-test
	MILTOAST_KERNEL=scalar /tmp/miltoast-kernels-test
	$(CC) $(CFLAGS) $(SAN) engine/miltoast.c engine/test_features.c -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc -lm -pthread -o /tmp/miltoast-features-test
	/tmp/miltoast-features-test
	$(CC) $(CFLAGS) $(SAN) -O1 -DMT_CHECK_BOUNDS -include stdio.h engine/miltoast.c engine/oracle/ref.c engine/fuzz_diff.c -lm -pthread -o /tmp/miltoast-fuzz-diff
	/tmp/miltoast-fuzz-diff 150 1
	MILTOAST_KERNEL=scalar /tmp/miltoast-fuzz-diff 50 2
	$(CC) $(CFLAGS) -O2 engine/miltoast.c engine/test_load.c -lm -pthread -o /tmp/miltoast-load-test
	/tmp/miltoast-load-test

# A longer differential fuzz run: make fuzz ITER=5000 SEED=7
ITER ?= 2000
SEED ?= 1
fuzz:
	$(CC) $(CFLAGS) $(SAN) -O1 -DMT_CHECK_BOUNDS -include stdio.h engine/miltoast.c engine/oracle/ref.c engine/fuzz_diff.c -lm -pthread -o /tmp/miltoast-fuzz-diff
	/tmp/miltoast-fuzz-diff $(ITER) $(SEED)

# Coverage-guided fuzzing. It needs clang with libFuzzer.
fuzz-libfuzzer:
	clang -std=c11 -g -O1 -DMT_LIBFUZZER -DMT_CHECK_BOUNDS -include stdio.h -fsanitize=fuzzer,address,undefined engine/miltoast.c engine/oracle/ref.c engine/fuzz_diff.c -lm -pthread -o /tmp/miltoast-libfuzzer
	/tmp/miltoast-libfuzzer -max_total_time=300

bench:
	$(CC) $(CFLAGS) -O2 engine/miltoast.c engine/bench_miltoast.c -lm -pthread -o /tmp/miltoast-bench
	/tmp/miltoast-bench

# Static binary for the combination benchmark (bench/README.md).
bench-combos:
	$(CC) $(CFLAGS) -O2 -static engine/miltoast.c engine/bench_combos.c -lm -pthread -o /tmp/bench_combos

# Coverage-guided fuzzing of the snapshot decoder. It needs clang with libFuzzer. FUZZ_SECONDS bounds the run. Corpus stays in /tmp.
FUZZ_SECONDS ?= 30
fuzz-snapshot:
	clang -std=c11 -g -O1 -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer engine/miltoast.c engine/fuzz_snapshot.c -lm -pthread -o /tmp/miltoast-fuzz-snapshot
	mkdir -p /tmp/miltoast-snapshot-corpus
	/tmp/miltoast-fuzz-snapshot -max_total_time=$(FUZZ_SECONDS) -rss_limit_mb=1024 /tmp/miltoast-snapshot-corpus

clean:
	rm -f libmiltoast.a

include tests/tests.mk
