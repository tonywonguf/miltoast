#include "miltoast.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    mt_db *db = mt_new();
    float *vector = calloc(4096, sizeof(*vector));
    assert(db && vector);
    assert(mt_create(db, "limit", 4096, MT_L2) == MT_OK);
    char id[32];
    // @spec CORE-033, CORE-034, CORE-035, CORE-036, CORE-037
    for (int i = 0; i < 32768; ++i) {
        snprintf(id, sizeof(id), "id%d", i);
        assert(mt_insert(db, "limit", id, vector, 4096) == MT_OK);
    }
    assert(mt_insert(db, "limit", "extra", vector, 4096) == MT_CAPACITY_EXCEEDED);
    assert(mt_replace(db, "limit", "id0", vector, 4096) == MT_OK);
    bool deleted = false;
    assert(mt_delete(db, "limit", "id0", &deleted) == MT_OK && deleted);
    assert(mt_insert(db, "limit", "extra", vector, 4096) == MT_OK);
    mt_free(db);
    free(vector);
    return 0;
}
