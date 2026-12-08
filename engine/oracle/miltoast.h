#ifndef MILTOAST_H
#define MILTOAST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct mt_db mt_db;
typedef enum { MT_L2, MT_COSINE, MT_IP } mt_metric;
typedef enum {
    MT_OK, MT_INVALID_NAME, MT_INVALID_DIMENSION, MT_INVALID_METRIC,
    MT_COLLECTION_EXISTS, MT_COLLECTION_NOT_FOUND, MT_INVALID_ID,
    MT_DIMENSION_MISMATCH, MT_NON_FINITE_VECTOR, MT_ZERO_NORM, MT_INVALID_K,
    MT_RECORD_EXISTS, MT_RECORD_NOT_FOUND, MT_CAPACITY_EXCEEDED, MT_OUT_OF_MEMORY
} mt_status;
typedef struct { char *id; double distance; } mt_hit;
typedef struct { mt_hit *hits; size_t count; } mt_results;

mt_db *mt_new(void);
void mt_free(mt_db *db);
const char *mt_status_name(mt_status status);
mt_status mt_create(mt_db *db, const char *name, size_t dimension, mt_metric metric);
mt_status mt_insert(mt_db *db, const char *name, const char *id, const float *vector, size_t length);
mt_status mt_replace(mt_db *db, const char *name, const char *id, const float *vector, size_t length);
mt_status mt_get(mt_db *db, const char *name, const char *id, float **vector, size_t *length);
void mt_vector_free(float *vector);
mt_status mt_delete(mt_db *db, const char *name, const char *id, bool *deleted);
mt_status mt_search(mt_db *db, const char *name, const float *query, size_t length, int k, mt_results *results);
void mt_results_free(mt_results *results);

#endif
