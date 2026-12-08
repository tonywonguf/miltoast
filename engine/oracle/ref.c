/* Test oracle: the exact-search core as of commit 30e5265, with renamed
 * symbols. The differential fuzz test (fuzz_diff.c) compares the current core
 * against this copy. Do not change miltoast_v1.c. */
#define mt_db ref_mt_db
#define mt_new ref_mt_new
#define mt_free ref_mt_free
#define mt_status_name ref_mt_status_name
#define mt_create ref_mt_create
#define mt_insert ref_mt_insert
#define mt_replace ref_mt_replace
#define mt_get ref_mt_get
#define mt_vector_free ref_mt_vector_free
#define mt_delete ref_mt_delete
#define mt_search ref_mt_search
#define mt_results_free ref_mt_results_free
#define mt_snapshot_encode ref_mt_snapshot_encode
#define mt_snapshot_decode ref_mt_snapshot_decode
#include "miltoast_v1.c"
