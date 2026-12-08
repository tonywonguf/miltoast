#include "tap.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int total, failed_tests, skipped_tests;
static bool in_test, cur_failed, cur_skipped;
static char cur_desc[256];
static const char *cur_skip_reason;

bool tap_test_begin(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cur_desc, sizeof(cur_desc), fmt, ap);
    va_end(ap);
    in_test = true;
    cur_failed = cur_skipped = false;
    cur_skip_reason = NULL;
    return true;
}

void tap_test_end(void) {
    if (!in_test) return;
    ++total;
    if (cur_skipped) {
        ++skipped_tests;
        printf("ok %d - %s # SKIP %s\n", total, cur_desc, cur_skip_reason ? cur_skip_reason : "");
    } else if (cur_failed) {
        ++failed_tests;
        printf("not ok %d - %s\n", total, cur_desc);
    } else {
        printf("ok %d - %s\n", total, cur_desc);
    }
    fflush(stdout);
    in_test = false;
}

void tap_skip_current(const char *reason) {
    cur_skipped = true;
    cur_skip_reason = reason;
}

static void fail_head(const char *file, int line) {
    cur_failed = true;
    fprintf(stderr, "# check failed at %s:%d\n", file, line);
}

void tap_check_bool(int ok, const char *expr, const char *file, int line) {
    if (ok) return;
    fail_head(file, line);
    fprintf(stderr, "#    check(%s) is false\n", expr);
}

void tap_check_int(int ok, long long a, const char *op, long long b, const char *ea, const char *eb, const char *file, int line) {
    if (ok) return;
    fail_head(file, line);
    fprintf(stderr, "#    check_int(%s %s %s) failed\n#    left:  %lld\n#    right: %lld\n", ea, op, eb, a, b);
}

void tap_check_uint(int ok, unsigned long long a, const char *op, unsigned long long b, const char *ea, const char *eb, const char *file, int line) {
    if (ok) return;
    fail_head(file, line);
    fprintf(stderr, "#    check_uint(%s %s %s) failed\n#    left:  %llu\n#    right: %llu\n", ea, op, eb, a, b);
}

void tap_check_str(const char *a, const char *b, const char *ea, const char *eb, const char *file, int line) {
    if (a && b && strcmp(a, b) == 0) return;
    fail_head(file, line);
    fprintf(stderr, "#    check_str(%s, %s) failed\n#    left:  %s%s%s\n#    right: %s%s%s\n", ea, eb,
            a ? "\"" : "", a ? a : "(null)", a ? "\"" : "", b ? "\"" : "", b ? b : "(null)", b ? "\"" : "");
}

int test_done(void) {
    printf("1..%d\n", total);
    if (failed_tests) fprintf(stderr, "# %d of %d tests failed\n", failed_tests, total);
    return failed_tests ? 1 : 0;
}
