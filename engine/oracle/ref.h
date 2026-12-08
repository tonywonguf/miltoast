/* Declarations of the renamed oracle core (see ref.c). Types match miltoast.h. */
#ifndef MILTOAST_REF_H
#define MILTOAST_REF_H
#include "../miltoast.h"
typedef struct ref_mt_db ref_mt_db;
ref_mt_db *ref_mt_new(void);
void ref_mt_free(ref_mt_db *db);
mt_status ref_mt_create(ref_mt_db *db, const char *name, size_t dimension, mt_metric metric);
mt_status ref_mt_insert(ref_mt_db *db, const char *name, const char *id, const float *vector, size_t length);
mt_status ref_mt_replace(ref_mt_db *db, const char *name, const char *id, const float *vector, size_t length);
mt_status ref_mt_get(ref_mt_db *db, const char *name, const char *id, float **vector, size_t *length);
mt_status ref_mt_delete(ref_mt_db *db, const char *name, const char *id, bool *deleted);
mt_status ref_mt_search(ref_mt_db *db, const char *name, const float *query, size_t length, int k, mt_results *results);
void ref_mt_vector_free(float *vector);
void ref_mt_results_free(mt_results *results);
#endif
