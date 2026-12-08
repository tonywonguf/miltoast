/* Small TAP unit test library (idea from git/git t/unit-tests/test-lib.h).
 * Use TEST(body, "description") for each test case. Inside a test, use the
 * check macros. A failed check prints both values and file:line to stderr,
 * marks the test as failed and continues. The plan "1..N" prints at the
 * end (lazy plan). test_done() returns the process exit code. */
#ifndef MT_TAP_H
#define MT_TAP_H

#include <stdbool.h>

/* Run one test. body is a block of statements. The test fails if any check in it fails. */
#define TEST(body, ...) \
    do { if (tap_test_begin(__VA_ARGS__)) { body; } tap_test_end(); } while (0)

/* Mark the current test as skipped with a reason. Use inside TEST. */
#define test_skip(reason) tap_skip_current(reason)

#define check(cond) tap_check_bool((cond) ? 1 : 0, #cond, __FILE__, __LINE__)
#define check_int(a, op, b) do { long long tap_a = (long long)(a), tap_b = (long long)(b); \
    tap_check_int(tap_a op tap_b, tap_a, #op, tap_b, #a, #b, __FILE__, __LINE__); } while (0)
#define check_uint(a, op, b) do { unsigned long long tap_a = (unsigned long long)(a), tap_b = (unsigned long long)(b); \
    tap_check_uint(tap_a op tap_b, tap_a, #op, tap_b, #a, #b, __FILE__, __LINE__); } while (0)
#define check_str(a, b) tap_check_str((a), (b), #a, #b, __FILE__, __LINE__)

/* Print the plan and return the exit code: 0 if all tests passed, 1 otherwise. */
int test_done(void);

/* Internal functions. Use the macros above. */
bool tap_test_begin(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void tap_test_end(void);
void tap_skip_current(const char *reason);
void tap_check_bool(int ok, const char *expr, const char *file, int line);
void tap_check_int(int ok, long long a, const char *op, long long b, const char *ea, const char *eb, const char *file, int line);
void tap_check_uint(int ok, unsigned long long a, const char *op, unsigned long long b, const char *ea, const char *eb, const char *file, int line);
void tap_check_str(const char *a, const char *b, const char *ea, const char *eb, const char *file, int line);

#endif
