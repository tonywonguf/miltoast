#include "miltoast.h"
#include <assert.h>
#include <math.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OK(expr) assert((expr) == MT_OK)

int main(void) {
    mt_db *db = mt_new();
    assert(db);
    float origin[] = {0, 0}, right[] = {1, 0}, left[] = {-1, 0};
    mt_results hits = {0};
    float *copy = NULL;
    size_t length = 0;
    bool deleted = false;

    // @spec CORE-001, CORE-002, CORE-003, CORE-004, CORE-005, CORE-006, CORE-007, CORE-008
    OK(mt_create(db, "a", 2, MT_L2));
    OK(mt_create(db, "b", 2, MT_L2));
    assert(mt_create(db, "a", 2, MT_L2) == MT_COLLECTION_EXISTS);
    assert(mt_create(db, "bad name", 2, MT_L2) == MT_INVALID_NAME);
    assert(mt_create(db, "zero", 0, MT_L2) == MT_INVALID_DIMENSION);
    assert(mt_create(db, "bad", 2, (mt_metric)42) == MT_INVALID_METRIC);
    assert(mt_insert(db, "none", "x", right, 2) == MT_COLLECTION_NOT_FOUND);
    assert(mt_insert(db, "a", "bad id", right, 2) == MT_INVALID_ID);
    OK(mt_insert(db, "a", "x", right, 2));
    OK(mt_insert(db, "b", "x", left, 2));

    // @spec CORE-009, CORE-010, CORE-011, CORE-012, CORE-016, CORE-040
    assert(mt_insert(db, "a", "bad", right, 1) == MT_DIMENSION_MISMATCH);
    float nan[] = {NAN, 0};
    assert(mt_insert(db, "a", "bad", nan, 2) == MT_NON_FINITE_VECTOR);
    assert(mt_insert(db, "a", "x", nan, 2) == MT_NON_FINITE_VECTOR);
    assert(mt_insert(db, "a", "bad", NULL, 2) == MT_DIMENSION_MISMATCH);
    OK(mt_create(db, "cos", 2, MT_COSINE));
    assert(mt_insert(db, "cos", "z", origin, 2) == MT_ZERO_NORM);
    assert(mt_search(db, "cos", origin, 2, 0, &hits) == MT_ZERO_NORM);

    // @spec CORE-013, CORE-014, CORE-015, CORE-017, CORE-018, CORE-019, CORE-020, CORE-021, CORE-022, CORE-023, CORE-024
    right[0] = 8;
    OK(mt_get(db, "a", "x", &copy, &length));
    assert(length == 2 && copy[0] == 1);
    copy[0] = 9;
    mt_vector_free(copy);
    assert(mt_insert(db, "a", "x", left, 2) == MT_RECORD_EXISTS);
    assert(mt_replace(db, "a", "absent", left, 2) == MT_RECORD_NOT_FOUND);
    OK(mt_replace(db, "a", "x", left, 2));
    OK(mt_get(db, "a", "x", &copy, &length));
    assert(copy[0] == -1);
    mt_vector_free(copy);
    assert(mt_get(db, "a", "absent", &copy, &length) == MT_RECORD_NOT_FOUND);
    OK(mt_delete(db, "a", "x", &deleted));
    assert(deleted);
    OK(mt_delete(db, "a", "x", &deleted));
    assert(!deleted);

    // @spec CORE-025, CORE-026, CORE-027, CORE-028, CORE-029, CORE-030, CORE-031, CORE-039
    right[0] = 1;
    OK(mt_insert(db, "a", "z", right, 2));
    OK(mt_insert(db, "a", "a", left, 2));
    OK(mt_insert(db, "a", "origin", origin, 2));
    OK(mt_search(db, "a", origin, 2, 3, &hits));
    assert(hits.count == 3 && strcmp(hits.hits[0].id, "origin") == 0);
    assert(strcmp(hits.hits[1].id, "a") == 0 && hits.hits[1].distance == 1);
    assert(strcmp(hits.hits[2].id, "z") == 0);
    assert(hits.hits[0].distance == 0 && !signbit(hits.hits[0].distance));
    mt_results_free(&hits);
    assert(mt_search(db, "a", origin, 2, -1, &hits) == MT_INVALID_K);
    OK(mt_search(db, "a", origin, 2, 0, &hits));
    assert(hits.count == 0);
    mt_results_free(&hits);
    float aligned[] = {3, 0}, opposed[] = {-2, 0}, perpendicular[] = {0, 4};
    OK(mt_insert(db, "cos", "aligned", aligned, 2));
    OK(mt_insert(db, "cos", "opposed", opposed, 2));
    OK(mt_insert(db, "cos", "perpendicular", perpendicular, 2));
    OK(mt_search(db, "cos", right, 2, 3, &hits));
    assert(hits.count == 3 && hits.hits[0].distance == 0 && hits.hits[1].distance == 1 && hits.hits[2].distance == 2);
    mt_results_free(&hits);
    OK(mt_create(db, "ip", 2, MT_IP));
    OK(mt_insert(db, "ip", "high", aligned, 2));
    OK(mt_insert(db, "ip", "low", opposed, 2));
    OK(mt_search(db, "ip", right, 2, 2, &hits));
    assert(strcmp(hits.hits[0].id, "high") == 0 && hits.hits[0].distance == -3);
    mt_results_free(&hits);
    // @spec CORE-002, CORE-003, CORE-006, CORE-007, CORE-009, CORE-010, CORE-011, CORE-029, CORE-030, CORE-040
    assert(mt_create(db, NULL, 2, MT_L2) == MT_INVALID_NAME);
    assert(mt_create(db, "upper", 4097, MT_L2) == MT_INVALID_DIMENSION);
    assert(mt_insert(db, "a", NULL, right, 2) == MT_INVALID_ID);
    assert(mt_insert(db, "a", "null", NULL, 2) == MT_DIMENSION_MISMATCH);
    assert(mt_get(db, "a", "a", NULL, &length) == MT_INVALID_DIMENSION);
    assert(mt_delete(db, "a", "a", NULL) == MT_INVALID_ID);
    assert(mt_search(db, "a", origin, 2, 1001, &hits) == MT_INVALID_K);
    assert(mt_search(db, "a", origin, 1, 0, &hits) == MT_DIMENSION_MISMATCH);
    assert(mt_insert(db, "cos", "z", origin, 2) == MT_ZERO_NORM);
    float infinity[] = {INFINITY, 0};
    assert(mt_search(db, "a", infinity, 2, 0, &hits) == MT_NON_FINITE_VECTOR);
    OK(mt_create(db, "empty", 2, MT_L2));
    OK(mt_search(db, "empty", origin, 2, 1, &hits));
    assert(hits.count == 0);
    mt_results_free(&hits);

    // @spec CORE-025, CORE-028, CORE-031
    float extremes[] = {FLT_MAX, -FLT_MAX};
    OK(mt_insert(db, "empty", "extremes", extremes, 2));
    OK(mt_search(db, "empty", extremes, 2, 1, &hits));
    assert(hits.count == 1 && isfinite(hits.hits[0].distance));
    mt_results_free(&hits);

    // @spec CORE-005, CORE-032, CORE-033, CORE-035, CORE-037
    char name[32];
    for (int i = 5; i < 16; ++i) {
        snprintf(name, sizeof(name), "collection%d", i);
        OK(mt_create(db, name, 1, MT_L2));
    }
    assert(mt_create(db, "overflow", 1, MT_L2) == MT_CAPACITY_EXCEEDED);
    mt_free(db);
    db = mt_new();
    assert(db);
    OK(mt_create(db, "limit", 1, MT_L2));
    float value[] = {1};
    for (int i = 0; i < 100000; ++i) {
        snprintf(name, sizeof(name), "id%d", i);
        OK(mt_insert(db, "limit", name, value, 1));
    }
    assert(mt_insert(db, "limit", "extra", value, 1) == MT_CAPACITY_EXCEEDED);
    OK(mt_delete(db, "limit", "id123", &deleted));
    assert(deleted);
    assert(mt_get(db, "limit", "id124", &copy, &length) == MT_OK);
    assert(*copy == 1); mt_vector_free(copy);
    OK(mt_insert(db, "limit", "extra", value, 1));
    mt_free(db);
    return 0;
}
