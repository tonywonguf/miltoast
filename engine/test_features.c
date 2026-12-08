/* Unit tests for the seven search feature switches.
 *
 * Each valid combination of switches is compared with the reference
 * collection (no switches). Exact combinations must give the same IDs and the
 * same distances, bit for bit. HNSW combinations must give valid results and
 * a minimum recall. The program wraps malloc, calloc and realloc, so it can
 * make each allocation of a mutation fail in turn. After each failure, the
 * collection must be the same as before the call.
 */
#include "miltoast.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* GCC/Clang ELF linker wraps only calls made by the engine, not C library internals. */
static long fail_at; /* 0 = no failure; n = make the n-th allocation fail */
static int alloc_fail(void) { return fail_at > 0 && --fail_at == 0; }
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void *__real_realloc(void *, size_t);
void *__wrap_malloc(size_t n) { return alloc_fail() ? NULL : __real_malloc(n); }
void *__wrap_calloc(size_t m, size_t n) { return alloc_fail() ? NULL : __real_calloc(m, n); }
void *__wrap_realloc(void *p, size_t n) { return alloc_fail() ? NULL : __real_realloc(p, n); }

#define OK(expr) assert((expr) == MT_OK)
#define DIM 13
#define N 400

static uint64_t rng = 0x9e3779b97f4a7c15ULL;
static double unit(void) {
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}
static void random_vector(float *v) { for (int i = 0; i < DIM; ++i) v[i] = (float)(unit() * 2 - 1); }
static mt_options with(unsigned features) { mt_options o = mt_reference_options(); o.features = features; return o; }
static int valid_pair(unsigned f) { return !((f & MT_FEATURE_HNSW) && (f & MT_FEATURE_BLOCKED)); }

static const char *words[] = {"alpha", "beta", "gamma", "delta", "omega", "sigma", "kappa", "theta"};
static void record_text(int i, char *buf, size_t len) {
    snprintf(buf, len, "%s %s Record-%d %s", words[i % 8], words[(i / 8) % 8], i, i % 5 ? "" : "omega");
}

/* Apply the same operations to every collection in names[]. */
static void load(mt_db *db, const char *const *names, size_t nn, mt_metric metric) {
    char id[16], text[96];
    float v[DIM];
    for (int i = 0; i < N; ++i) {
        random_vector(v);
        if (i % 7 == 0) memcpy(v, (float[DIM]){0.5f, -0.25f}, sizeof(v)); /* duplicates give ties */
        snprintf(id, sizeof(id), "r%03d", i);
        record_text(i, text, sizeof(text));
        for (size_t c = 0; c < nn; ++c) {
            OK(mt_insert(db, names[c], id, v, DIM));
            mt_status s = mt_set_text(db, names[c], id, text);
            assert(s == MT_OK || s == MT_FEATURE_DISABLED);
        }
    }
    for (int i = 0; i < N; i += 9) {
        snprintf(id, sizeof(id), "r%03d", i);
        for (size_t c = 0; c < nn; ++c) { bool d = false; OK(mt_delete(db, names[c], id, &d)); assert(d); }
    }
    for (int i = 1; i < N; i += 11) {
        if (i % 9 == 0) continue; /* deleted above */
        random_vector(v);
        snprintf(id, sizeof(id), "r%03d", i);
        for (size_t c = 0; c < nn; ++c) OK(mt_replace(db, names[c], id, v, DIM));
    }
    (void)metric;
}

static double distance_of(const mt_results *all, const char *id) {
    for (size_t i = 0; i < all->count; ++i) if (strcmp(all->hits[i].id, id) == 0) return all->hits[i].distance;
    return NAN;
}

// @spec CORE-046, CORE-047
/* The core allows 16 collections, so each group has the reference and 15 others. */
static void check_group(mt_metric metric, const unsigned *features, size_t nf) {
    mt_db *db = mt_new();
    assert(db);
    char names[16][8];
    const char *list[16];
    mt_options ref_opts = with(0);
    OK(mt_create_ex(db, "ref", DIM, metric, &ref_opts));
    list[0] = "ref";
    for (size_t c = 0; c < nf; ++c) {
        mt_options o = with(features[c]);
        snprintf(names[c], sizeof(names[c]), "f%02x", features[c]);
        OK(mt_create_ex(db, names[c], DIM, metric, &o));
        list[c + 1] = names[c];
    }
    rng = 0x9e3779b97f4a7c15ULL;
    load(db, list, nf + 1, metric);
    double recall[16] = {0};
    int queries = 30, k = 10;
    for (int qn = 0; qn < queries; ++qn) {
        float q[DIM];
        random_vector(q);
        mt_results ref = {0}, all = {0};
        OK(mt_search(db, "ref", q, DIM, k, &ref));
        OK(mt_search(db, "ref", q, DIM, 1000, &all));
        for (size_t c = 0; c < nf; ++c) {
            mt_results got = {0};
            OK(mt_search(db, names[c], q, DIM, k, &got));
            assert(got.count == ref.count);
            if (!(features[c] & MT_FEATURE_HNSW)) {
                for (size_t i = 0; i < got.count; ++i) {
                    assert(strcmp(got.hits[i].id, ref.hits[i].id) == 0);
                    assert(memcmp(&got.hits[i].distance, &ref.hits[i].distance, sizeof(double)) == 0);
                }
            } else {
                size_t hit = 0;
                for (size_t i = 0; i < got.count; ++i) {
                    assert(got.hits[i].distance == distance_of(&all, got.hits[i].id));
                    if (i) assert(got.hits[i - 1].distance < got.hits[i].distance ||
                                  (got.hits[i - 1].distance == got.hits[i].distance && strcmp(got.hits[i - 1].id, got.hits[i].id) < 0));
                    if (got.hits[i].distance <= ref.hits[ref.count - 1].distance) ++hit;
                }
                recall[c] += (double)hit / (double)ref.count;
            }
            mt_results_free(&got);
        }
        mt_results_free(&ref);
        mt_results_free(&all);
    }
    for (size_t c = 0; c < nf; ++c)
        if ((features[c] & MT_FEATURE_HNSW) && recall[c] / queries < 0.9) {
            fprintf(stderr, "metric %d features %#x recall %.3f\n", metric, features[c], recall[c] / queries);
            assert(0);
        }
    mt_free(db);
}
static size_t check_combinations(mt_metric metric) {
    unsigned group[15];
    size_t ng = 0, total = 0;
    for (unsigned f = 1; f <= MT_FEATURE_ALL; ++f) {
        if (!valid_pair(f)) continue;
        group[ng++] = f;
        ++total;
        if (ng == 15 || f == MT_FEATURE_ALL) { check_group(metric, group, ng); ng = 0; }
    }
    if (ng) check_group(metric, group, ng);
    return total + 1;
}

// @spec CORE-044, CORE-045
static void check_options(void) {
    for (unsigned f = 0; f <= 0xff; ++f) {
        mt_options o = with(f);
        mt_status want = f > MT_FEATURE_ALL || !valid_pair(f) ? MT_INVALID_OPTIONS : MT_OK;
        assert(mt_options_check(&o) == want);
    }
    assert(mt_options_check(NULL) == MT_INVALID_OPTIONS);
    mt_options o = with(MT_FEATURE_PARTITION);
    o.partitions = 1; assert(mt_options_check(&o) == MT_INVALID_OPTIONS);
    o.partitions = 65; assert(mt_options_check(&o) == MT_INVALID_OPTIONS);
    o.partitions = 2; OK(mt_options_check(&o));
    o = with(0); o.partitions = 4; assert(mt_options_check(&o) == MT_INVALID_OPTIONS);
    o = with(MT_FEATURE_HNSW); o.hnsw_m = 3; assert(mt_options_check(&o) == MT_INVALID_OPTIONS);
    o.hnsw_m = 0; o.hnsw_ef_construction = 7; assert(mt_options_check(&o) == MT_INVALID_OPTIONS);
    o.hnsw_ef_construction = 0; o.hnsw_ef_search = 4097; assert(mt_options_check(&o) == MT_INVALID_OPTIONS);

    mt_db *db = mt_new();
    o = with(MT_FEATURE_HNSW | MT_FEATURE_BLOCKED);
    assert(mt_create_ex(db, "bad", 2, MT_L2, &o) == MT_INVALID_OPTIONS);
    assert(mt_create_ex(db, "bad", 2, MT_L2, NULL) == MT_INVALID_OPTIONS);
    float v[2] = {0};
    assert(mt_insert(db, "bad", "x", v, 2) == MT_COLLECTION_NOT_FOUND);
    o = with(MT_FEATURE_PARTITION | MT_FEATURE_HNSW);
    OK(mt_create_ex(db, "p", 2, MT_L2, &o));
    mt_options got;
    OK(mt_collection_options(db, "p", &got));
    assert(got.features == o.features && got.partitions == 4 && got.hnsw_m == 16 &&
           got.hnsw_ef_construction == 200 && got.hnsw_ef_search == 64);
    assert(mt_collection_options(db, "p", NULL) == MT_INVALID_OPTIONS);
    assert(mt_collection_options(db, "none", &got) == MT_COLLECTION_NOT_FOUND);
    OK(mt_create(db, "d", 2, MT_L2));
    OK(mt_collection_options(db, "d", &got));
    mt_options def = mt_default_options();
    assert(got.features == def.features);
    /* The default must be an exact combination. */
    assert(!(def.features & MT_FEATURE_HNSW));
    mt_free(db);
}

// @spec CORE-050, CORE-051, CORE-052
static void check_hybrid(void) {
    mt_db *db = mt_new();
    mt_options h = with(MT_FEATURE_HYBRID);
    OK(mt_create_ex(db, "h", 2, MT_L2, &h));
    OK(mt_create(db, "plain", 2, MT_L2));
    float a[2] = {0, 0}, b[2] = {1, 0}, c[2] = {5, 5}, q[2] = {0, 0};
    OK(mt_insert(db, "h", "a", a, 2));
    OK(mt_insert(db, "h", "b", b, 2));
    OK(mt_insert(db, "h", "c", c, 2));
    OK(mt_insert(db, "plain", "a", a, 2));
    mt_results r = {0};
    assert(mt_set_text(db, "plain", "a", "x") == MT_FEATURE_DISABLED);
    assert(mt_search_hybrid(db, "plain", q, 2, "x", 0.5, 3, &r) == MT_FEATURE_DISABLED);
    assert(mt_set_text(db, "h", "zz", "x") == MT_RECORD_NOT_FOUND);
    assert(mt_set_text(db, "h", "a", "tab\there") == MT_INVALID_TEXT);
    assert(mt_set_text(db, "h", "a", NULL) == MT_INVALID_TEXT);
    assert(mt_set_text(db, "h", "bad id", "x") == MT_INVALID_ID);
    assert(mt_search_hybrid(db, "h", q, 2, "x", 1.5, 3, &r) == MT_INVALID_OPTIONS);
    assert(mt_search_hybrid(db, "h", q, 2, "x", NAN, 3, &r) == MT_INVALID_OPTIONS);
    assert(mt_search_hybrid(db, "h", q, 2, "x", 0.5, -1, &r) == MT_INVALID_K);
    assert(mt_search_hybrid(db, "h", q, 1, "x", 0.5, 3, &r) == MT_DIMENSION_MISMATCH);
    OK(mt_set_text(db, "h", "a", "red apple"));
    OK(mt_set_text(db, "h", "b", "green pear"));
    OK(mt_set_text(db, "h", "c", "Purple PLUM plum"));
    /* Ratio 1: vector order only. */
    OK(mt_search_hybrid(db, "h", q, 2, "plum", 1, 3, &r));
    assert(r.count == 3 && !strcmp(r.hits[0].id, "a") && !strcmp(r.hits[1].id, "b") && !strcmp(r.hits[2].id, "c"));
    assert(r.hits[0].distance == 0);
    mt_results_free(&r);
    /* Ratio 0: keyword order only; the match is case-insensitive. */
    OK(mt_search_hybrid(db, "h", q, 2, "PLUM", 0, 3, &r));
    assert(r.count == 1 && !strcmp(r.hits[0].id, "c") && r.hits[0].distance == 0);
    mt_results_free(&r);
    /* Ratio 0.3: the strong keyword match is first. */
    OK(mt_search_hybrid(db, "h", q, 2, "plum", 0.3, 3, &r));
    assert(r.count == 3 && !strcmp(r.hits[0].id, "c"));
    mt_results_free(&r);
    /* A replaced text and a deleted record do not stay in the index. */
    OK(mt_set_text(db, "h", "c", "nothing"));
    OK(mt_search_hybrid(db, "h", q, 2, "plum", 0, 3, &r));
    assert(r.count == 0);
    mt_results_free(&r);
    OK(mt_set_text(db, "h", "c", "plum"));
    bool d = false;
    OK(mt_delete(db, "h", "a", &d));
    OK(mt_search_hybrid(db, "h", q, 2, "apple plum", 0, 3, &r));
    assert(r.count == 1 && !strcmp(r.hits[0].id, "c"));
    mt_results_free(&r);
    /* The record that moved into the deleted slot keeps its text. */
    OK(mt_search_hybrid(db, "h", q, 2, "pear", 0, 3, &r));
    assert(r.count == 1 && !strcmp(r.hits[0].id, "b"));
    mt_results_free(&r);
    mt_free(db);
}

/* Logical state: every record vector and the top 20 of two queries. */
typedef struct { char text[64 * 1024]; size_t len; } state;
static void snapshot_state(mt_db *db, const char *name, state *s) {
    s->len = 0;
    char id[16];
    for (int i = 0; i < 40; ++i) {
        snprintf(id, sizeof(id), "r%03d", i);
        float *v = NULL;
        size_t n = 0;
        mt_status st = mt_get(db, name, id, &v, &n);
        s->len += (size_t)snprintf(s->text + s->len, sizeof(s->text) - s->len, "%s:%d", id, st);
        for (size_t j = 0; st == MT_OK && j < n; ++j) s->len += (size_t)snprintf(s->text + s->len, sizeof(s->text) - s->len, ",%a", v[j]);
        if (st == MT_OK) mt_vector_free(v);
    }
    float q[DIM] = {0.1f, 0.2f, -0.3f};
    for (int t = 0; t < 2; ++t) {
        mt_results r = {0};
        mt_status st = t ? mt_search_hybrid(db, name, q, DIM, "omega alpha", 0.5, 20, &r) : mt_search(db, name, q, DIM, 20, &r);
        if (st == MT_FEATURE_DISABLED) continue;
        assert(st == MT_OK);
        for (size_t i = 0; i < r.count; ++i)
            s->len += (size_t)snprintf(s->text + s->len, sizeof(s->text) - s->len, ";%s=%a", r.hits[i].id, r.hits[i].distance);
        mt_results_free(&r);
    }
}

typedef enum { OP_INSERT, OP_REPLACE, OP_DELETE, OP_TEXT } op_kind;
static mt_status run_op(mt_db *db, const char *name, op_kind op, int i) {
    char id[16];
    snprintf(id, sizeof(id), "r%03d", i);
    float v[DIM];
    for (int j = 0; j < DIM; ++j) v[j] = (float)(i * 31 % 17) / 17.0f - (float)j / 13.0f;
    bool d;
    switch (op) {
    case OP_INSERT: return mt_insert(db, name, id, v, DIM);
    case OP_REPLACE: return mt_replace(db, name, id, v, DIM);
    case OP_DELETE: return mt_delete(db, name, id, &d);
    default: return mt_set_text(db, name, id, "omega kappa omega new text");
    }
}

// @spec CORE-048
static void check_oom(unsigned features) {
    mt_db *db = mt_new();
    mt_options o = with(features);
    OK(mt_create_ex(db, "o", DIM, MT_COSINE, &o));
    for (int i = 0; i < 30; ++i) {
        OK(run_op(db, "o", OP_INSERT, i));
        if (features & MT_FEATURE_HYBRID) {
            char t[96], id[16];
            record_text(i, t, sizeof(t));
            snprintf(id, sizeof(id), "r%03d", i);
            OK(mt_set_text(db, "o", id, t));
        }
    }
    static state before, after;
    struct { op_kind op; int i; } ops[] = {{OP_INSERT, 35}, {OP_REPLACE, 3}, {OP_REPLACE, 0}, {OP_DELETE, 5}, {OP_DELETE, 29}, {OP_TEXT, 7}};
    for (size_t k = 0; k < sizeof(ops) / sizeof(*ops); ++k) {
        if (ops[k].op == OP_TEXT && !(features & MT_FEATURE_HYBRID)) continue;
        for (long n = 1;; ++n) {
            snapshot_state(db, "o", &before);
            fail_at = n;
            mt_status s = run_op(db, "o", ops[k].op, ops[k].i);
            int failed = fail_at == 0;
            fail_at = 0;
            if (s == MT_OK) { assert(!failed || ops[k].op == OP_DELETE); break; }
            assert(s == MT_OUT_OF_MEMORY);
            snapshot_state(db, "o", &after);
            if (before.len != after.len || memcmp(before.text, after.text, before.len)) {
                fprintf(stderr, "features %#x op %d alloc %ld changed state\n", features, ops[k].op, n);
                assert(0);
            }
            assert(n < 1000);
        }
    }
    mt_free(db);
}

int main(void) {
    check_options();
    check_hybrid();
    size_t combos = check_combinations(MT_L2);
    assert(combos == 96);
    check_combinations(MT_COSINE);
    check_combinations(MT_IP);
    unsigned oom[] = {0, MT_FEATURE_ALL & ~MT_FEATURE_BLOCKED, MT_FEATURE_ALL & ~MT_FEATURE_HNSW,
                      MT_FEATURE_HNSW | MT_FEATURE_INT8, MT_FEATURE_HYBRID, MT_FEATURE_BLOCKED | MT_FEATURE_PARTITION};
    for (size_t i = 0; i < sizeof(oom) / sizeof(*oom); ++i) check_oom(oom[i]);
    printf("test_features: options, hybrid, 96 combinations x 3 metrics, %zu OOM sets: pass\n", sizeof(oom) / sizeof(*oom));
    return 0;
}
