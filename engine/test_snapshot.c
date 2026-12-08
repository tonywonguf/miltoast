#include "miltoast.h"
#include "miltoast_snapshot.h"
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static mt_db *database(bool reverse) {
    mt_db *db = mt_new();
    assert(db);
    if (reverse) {
        assert(mt_create(db, "omega", 1, MT_IP) == MT_OK);
        assert(mt_create(db, "alpha", 2, MT_L2) == MT_OK);
    } else {
        assert(mt_create(db, "alpha", 2, MT_L2) == MT_OK);
        assert(mt_create(db, "omega", 1, MT_IP) == MT_OK);
    }
    float a[] = {1.25f, -0.0f}, b[] = {-3.5f, 4.0f}, c[] = {9.0f};
    if (reverse) {
        assert(mt_insert(db, "alpha", "b", b, 2) == MT_OK);
        assert(mt_insert(db, "alpha", "a", a, 2) == MT_OK);
    } else {
        assert(mt_insert(db, "alpha", "a", a, 2) == MT_OK);
        assert(mt_insert(db, "alpha", "b", b, 2) == MT_OK);
    }
    assert(mt_insert(db, "omega", "only", c, 1) == MT_OK);
    return db;
}

// @spec CORE-041
static void deterministic_encoding(void) {
    mt_db *first = database(false), *second = database(true);
    uint8_t *a = NULL, *b = NULL;
    size_t a_len = 0, b_len = 0;
    assert(mt_snapshot_encode(first, &a, &a_len));
    assert(mt_snapshot_encode(second, &b, &b_len));
    assert(a_len == b_len && memcmp(a, b, a_len) == 0);
    free(a);
    free(b);
    mt_free(first);
    mt_free(second);
}

// @spec CORE-042
static void decoding_preserves_database(void) {
    mt_db *source = database(false);
    uint8_t *bytes = NULL;
    size_t length = 0;
    assert(mt_snapshot_encode(source, &bytes, &length));
    mt_db *restored = mt_snapshot_decode(bytes, length);
    assert(restored);
    float *vector = NULL;
    size_t dimension = 0;
    assert(mt_get(restored, "alpha", "a", &vector, &dimension) == MT_OK);
    float expected[] = {1.25f, -0.0f};
    assert(dimension == 2 && memcmp(vector, expected, sizeof(expected)) == 0);
    mt_vector_free(vector);
    assert(mt_create(restored, "alpha", 1, MT_L2) == MT_COLLECTION_EXISTS);
    assert(mt_create(restored, "omega", 1, MT_IP) == MT_COLLECTION_EXISTS);
    float query[] = {1.0f};
    mt_results hits = {0};
    assert(mt_search(restored, "omega", query, 1, 1, &hits) == MT_OK);
    assert(hits.count == 1 && hits.hits[0].distance == -9.0);
    mt_results_free(&hits);
    free(bytes);
    mt_free(restored);
    mt_free(source);
}

static void rejected_after_change(const uint8_t *source, size_t length, size_t offset, uint32_t value) {
    uint8_t *copy = malloc(length);
    assert(copy);
    memcpy(copy, source, length);
    copy[offset] = (uint8_t)value;
    copy[offset + 1] = (uint8_t)(value >> 8);
    copy[offset + 2] = (uint8_t)(value >> 16);
    copy[offset + 3] = (uint8_t)(value >> 24);
    assert(mt_snapshot_decode(copy, length) == NULL);
    free(copy);
}

// @spec CORE-043
static void invalid_snapshots_are_rejected(void) {
    mt_db *source = database(false);
    uint8_t *bytes = NULL;
    size_t length = 0;
    assert(mt_snapshot_encode(source, &bytes, &length));
    assert(mt_snapshot_decode(bytes, length - 1) == NULL);
    uint8_t *trailing = malloc(length + 1);
    assert(trailing);
    memcpy(trailing, bytes, length);
    trailing[length] = 0;
    assert(mt_snapshot_decode(trailing, length + 1) == NULL);
    free(trailing);
    uint8_t *invalid_metric = malloc(length);
    assert(invalid_metric);
    memcpy(invalid_metric, bytes, length);
    invalid_metric[25] = 0xff;
    assert(mt_snapshot_decode(invalid_metric, length) == NULL);
    free(invalid_metric);
    rejected_after_change(bytes, length, 35, UINT32_C(0x7fc00000)); /* non-finite component */
    uint8_t *duplicate = malloc(length);
    assert(duplicate);
    memcpy(duplicate, bytes, length);
    duplicate[47] = 'a'; /* second record repeats the first record ID */
    assert(mt_snapshot_decode(duplicate, length) == NULL);
    memcpy(duplicate, bytes, length);
    memcpy(duplicate + 60, "alpha", 5); /* second collection repeats the first */
    assert(mt_snapshot_decode(duplicate, length) == NULL);
    free(duplicate);
    bytes[7] = '2';
    assert(mt_snapshot_decode(bytes, length) == NULL);
    free(bytes);
    mt_free(source);
}

// @spec CORE-043
static void damaged_snapshots_never_crash(void) {
    mt_db *source = database(false);
    uint8_t *bytes = NULL;
    size_t length = 0;
    assert(mt_snapshot_encode(source, &bytes, &length));
    for (size_t cut = 0; cut < length; ++cut) assert(mt_snapshot_decode(bytes, cut) == NULL);
    for (size_t i = 0; i < length; ++i) {
        for (unsigned bit = 0; bit < 8; ++bit) {
            bytes[i] ^= (uint8_t)(1u << bit);
            mt_db *db = mt_snapshot_decode(bytes, length);
            if (db) {
                uint8_t *again = NULL;
                size_t again_len = 0;
                assert(mt_snapshot_encode(db, &again, &again_len));
                mt_db *twice = mt_snapshot_decode(again, again_len);
                assert(twice);
                free(again);
                mt_free(twice);
                mt_free(db);
            }
            bytes[i] ^= (uint8_t)(1u << bit);
        }
    }
    free(bytes);
    mt_free(source);
}

int main(void) {
    deterministic_encoding();
    decoding_preserves_database();
    invalid_snapshots_are_rejected();
    damaged_snapshots_never_crash();
    return 0;
}
