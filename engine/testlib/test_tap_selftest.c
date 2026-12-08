/* Self test of the TAP library, and a port of engine/test_capacity.c as an example.
 * Run with: make test-tap. Run with the argument "fail" to see the failure paths:
 * that run must exit 1 and print five "not ok" lines. */
#include "tap.h"
#include "../miltoast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_passing_checks(void) {
    TEST({
        check(1 + 1 == 2);
        check_int(3, <, 4);
        check_int(-1, !=, 1);
        check_uint(5u, ==, 5u);
        check_str("abc", "abc");
    }, "all checks pass");
    TEST({ test_skip("not on this platform"); }, "skipped test");
}

static void test_failing_checks(void) {
    TEST({ check(1 == 2); }, "failing check");
    TEST({ check_int(7, ==, 8); }, "failing check_int");
    TEST({ check_uint(1u, >, 2u); }, "failing check_uint");
    TEST({ check_str("abc", "abd"); }, "failing check_str");
    TEST({ check_str(NULL, "x"); }, "null string");
}

/* Port of engine/test_capacity.c (the old file stays as it is). */
static void test_capacity(void) {
    mt_db *db = mt_new();
    float *vector = calloc(4096, sizeof(*vector));
    char id[32];
    TEST({
        check(db != NULL && vector != NULL);
        check_int(mt_create(db, "limit", 4096, MT_L2), ==, MT_OK);
    }, "create a collection of 4096 dimensions");
    TEST({
        for (int i = 0; i < 32768; ++i) {
            snprintf(id, sizeof(id), "id%d", i);
            check_int(mt_insert(db, "limit", id, vector, 4096), ==, MT_OK);
        }
    }, "insert up to the capacity limit");
    TEST({
        check_int(mt_insert(db, "limit", "extra", vector, 4096), ==, MT_CAPACITY_EXCEEDED);
        check_int(mt_replace(db, "limit", "id0", vector, 4096), ==, MT_OK);
        bool deleted = false;
        check_int(mt_delete(db, "limit", "id0", &deleted), ==, MT_OK);
        check(deleted);
        check_int(mt_insert(db, "limit", "extra", vector, 4096), ==, MT_OK);
    }, "full collection rejects insert until a record is deleted");
    mt_free(db);
    free(vector);
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "fail") == 0) {
        test_failing_checks();
        return test_done();
    }
    test_passing_checks();
    test_capacity();
    return test_done();
}
