#include "miltoast.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(void) {
    enum { RECORDS = 100000, DIMENSION = 768 };
    mt_db *db = mt_new();
    float *vector = calloc(DIMENSION, sizeof(*vector));
    if (!db || !vector || mt_create(db, "bench", DIMENSION, MT_L2) != MT_OK) return 1;
    clock_t start = clock();
    char id[32];
    for (int i = 0; i < RECORDS; ++i) {
        snprintf(id, sizeof(id), "v%d", i);
        vector[i % DIMENSION] = (float)i / RECORDS;
        if (mt_insert(db, "bench", id, vector, DIMENSION) != MT_OK) return 2;
        vector[i % DIMENSION] = 0;
    }
    clock_t inserted = clock();
    mt_results results = {0};
    if (mt_search(db, "bench", vector, DIMENSION, 10, &results) != MT_OK || results.count != 10) return 3;
    clock_t searched = clock();
    printf("records=%d dimension=%d insert_cpu_seconds=%.3f search_cpu_seconds=%.3f\n", RECORDS, DIMENSION,
           (double)(inserted - start) / CLOCKS_PER_SEC, (double)(searched - inserted) / CLOCKS_PER_SEC);
    mt_results_free(&results);
    mt_free(db);
    free(vector);
    return 0;
}
