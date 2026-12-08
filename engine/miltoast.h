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
    MT_RECORD_EXISTS, MT_RECORD_NOT_FOUND, MT_CAPACITY_EXCEEDED, MT_OUT_OF_MEMORY,
    MT_INVALID_OPTIONS, MT_FEATURE_DISABLED, MT_INVALID_TEXT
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

/* Optional search features. Each bit is one switch; zero is the reference
 * exact search. See docs/intent/core/core-design.md, "Search features". */
#define MT_FEATURE_HNSW      0x01u /* approximate HNSW graph index */
#define MT_FEATURE_INT8      0x02u /* int8 screening codes */
#define MT_FEATURE_BLOCKED   0x04u /* contiguous blocks, norms, streaming top-k */
#define MT_FEATURE_HYBRID    0x08u /* keyword index and hybrid ratio merge */
#define MT_FEATURE_BATCH4    0x10u /* four-vector scoring kernels */
#define MT_FEATURE_SIMD      0x20u /* run-time CPU kernel dispatch */
#define MT_FEATURE_PARTITION 0x40u /* parallel disjoint partitions */
#define MT_FEATURE_ALL       0x7fu

typedef struct {
    unsigned features;        /* MT_FEATURE_* bits */
    unsigned partitions;      /* 2-64 with MT_FEATURE_PARTITION, 0 = automatic */
    unsigned hnsw_m;          /* 4-64, 0 = 16 */
    unsigned hnsw_ef_construction; /* 8-4096, 0 = 200 */
    unsigned hnsw_ef_search;  /* 1-4096, 0 = 64 */
} mt_options;

mt_options mt_default_options(void);
mt_options mt_reference_options(void);
mt_status mt_options_check(const mt_options *options);
mt_status mt_create_ex(mt_db *db, const char *name, size_t dimension, mt_metric metric, const mt_options *options);
mt_status mt_collection_options(mt_db *db, const char *name, mt_options *options);
mt_status mt_set_text(mt_db *db, const char *name, const char *id, const char *text);
mt_status mt_search_hybrid(mt_db *db, const char *name, const float *query, size_t length, const char *text, double ratio, int k, mt_results *results);
const char *mt_kernel_name(void);

#endif
