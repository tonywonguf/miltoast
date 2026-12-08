#include "miltoast.h"
#include <assert.h>
#include <stddef.h>

/* GCC/Clang ELF linker wraps only calls made by the engine, not C library internals. */
static int fail_malloc;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t size) {
    if (fail_malloc) { fail_malloc = 0; return NULL; }
    return __real_malloc(size);
}

int main(void) {
    mt_db *db = mt_new();
    assert(db && mt_create(db, "a", 1, MT_L2) == MT_OK);
    float value = 2;
    // @spec CORE-012, CORE-017, CORE-019, CORE-038
    fail_malloc = 1;
    assert(mt_insert(db, "a", "x", &value, 1) == MT_OUT_OF_MEMORY);
    float *copy = NULL;
    size_t length = 0;
    assert(mt_get(db, "a", "x", &copy, &length) == MT_RECORD_NOT_FOUND);
    assert(mt_insert(db, "a", "x", &value, 1) == MT_OK);
    value = 4;
    fail_malloc = 1;
    assert(mt_replace(db, "a", "x", &value, 1) == MT_OUT_OF_MEMORY);
    assert(mt_get(db, "a", "x", &copy, &length) == MT_OK && *copy == 2);
    mt_vector_free(copy);
    mt_free(db);
    return 0;
}
