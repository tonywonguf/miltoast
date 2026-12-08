/* Differential fuzz test: current core (any feature combination) against the
 * frozen reference core in engine/oracle (commit 30e5265).
 *
 * Checks:
 *   - Every operation returns the same status in both cores.
 *   - Flat combinations (no HNSW): search gives the same IDs and bitwise the
 *     same distances as the reference.
 *   - HNSW combinations: search gives min(k, count) unique IDs, sorted by
 *     distance then ID, and each distance equals the reference distance of
 *     that ID.
 *   - Hybrid search equals an independent BM25 and ratio-merge model.
 *
 * Usage: fuzz_diff [ITERATIONS] [SEED]. With -DMT_LIBFUZZER, the file instead
 * defines LLVMFuzzerTestOneInput, and the input bytes drive the generator.
 */
#include "miltoast.h"
#include "oracle/ref.h"
static long hybrid_checks;
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t *fz_data;
static size_t fz_size, fz_pos;
static uint64_t rng_state;
static uint64_t rnd(void) {
    if (fz_data) {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v = v << 8 | (fz_pos < fz_size ? fz_data[fz_pos++] : 0);
        return v * 0x9e3779b97f4a7c15ULL + (fz_pos >> 3);
    }
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
static unsigned rn(unsigned n) { return n ? (unsigned)(rnd() % n) : 0; }
static double rf(void) { return (double)(rnd() >> 11) * 0x1p-53; }
static double gauss(void) { double u = rf() + 1e-12, v = rf(); return sqrt(-2 * log(u)) * cos(6.283185307179586 * v); }

static long failures;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); if (failures > 20) exit(1); } } while (0)

enum { DIST_GAUSS, DIST_INT, DIST_DUP, DIST_EXTREME, DIST_TINY, DIST_COUNT };
static float component(int dist) {
    switch (dist) {
    case DIST_INT: return (float)(int)rn(5) - 2;
    case DIST_DUP: return (float)(rn(2));
    case DIST_EXTREME: { double m = rn(3) == 0 ? 1e30 : rn(2) ? 1e-30 : 1; return (float)(gauss() * m); }
    case DIST_TINY: return (float)(gauss() * 1e-25);
    default: return (float)gauss();
    }
}
static void make_vector(float *v, size_t n, int dist) { for (size_t i = 0; i < n; ++i) v[i] = component(dist); }

static mt_options random_options(void) {
    mt_options o = {0};
    do o.features = rn(128); while ((o.features & MT_FEATURE_HNSW) && (o.features & MT_FEATURE_BLOCKED));
    if (o.features & MT_FEATURE_PARTITION) o.partitions = rn(2) ? 0 : 2 + rn(5);
    o.hnsw_m = 4 + rn(13);
    o.hnsw_ef_construction = 8 + rn(60);
    o.hnsw_ef_search = 1 + rn(64);
    return o;
}

/* Independent hybrid model ------------------------------------------------ */
#define MAX_IDS 64
static char texts[MAX_IDS][128];
static int has_text[MAX_IDS];
static int tokenize(const char *s, char out[][65], int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s && !isalnum((unsigned char)*s)) ++s;
        if (!*s) break;
        int len = 0;
        for (; *s && isalnum((unsigned char)*s); ++s) if (len < 64) out[n][len++] = (char)tolower((unsigned char)*s);
        out[n][len] = 0;
        ++n;
    }
    return n;
}
typedef struct { double score; char id[16]; } model_hit;
static int cmp_model(const void *a, const void *b) {
    const model_hit *x = a, *y = b;
    if (x->score > y->score) return -1;
    if (x->score < y->score) return 1;
    return strcmp(x->id, y->id);
}
static double vscore(mt_metric m, double d) {
    if (m == MT_COSINE) return 1 - d / 2;
    if (m == MT_IP) return 1 / (1 + exp(d));
    return 1 / (1 + d);
}
/* present[i]: record id i exists. vec: vector results from the core. */
static void check_hybrid(mt_db *db, const int *present, const float *q, size_t dim, mt_metric metric, const char *query, double ratio, int k, const mt_results *vec) {
    (void)dim;
    model_hit hits[2 * MAX_IDS];
    int nh = 0;
    for (size_t i = 0; ratio > 0 && i < vec->count; ++i) {
        hits[nh].score = ratio * vscore(metric, vec->hits[i].distance);
        snprintf(hits[nh++].id, 16, "%s", vec->hits[i].id);
    }
    /* BM25 over records with text. */
    char qt[64][65], dt[64][65];
    int nq = tokenize(query, qt, 64);
    double ndocs = 0, total = 0, score[MAX_IDS] = {0};
    int dl[MAX_IDS] = {0};
    for (int i = 0; i < MAX_IDS; ++i) if (present[i] && has_text[i]) { dl[i] = tokenize(texts[i], dt, 64); if (dl[i]) { ndocs++; total += dl[i]; } }
    for (int a = 0; ratio < 1 && ndocs && a < nq; ++a) {
        int dup = 0;
        for (int b = 0; b < a; ++b) dup |= strcmp(qt[a], qt[b]) == 0;
        if (dup) continue;
        int df = 0, tf[MAX_IDS] = {0};
        for (int i = 0; i < MAX_IDS; ++i) {
            if (!present[i] || !has_text[i]) continue;
            int n = tokenize(texts[i], dt, 64);
            for (int t = 0; t < n; ++t) tf[i] += strcmp(dt[t], qt[a]) == 0;
            df += tf[i] > 0;
        }
        if (!df) continue;
        double idf = log(1 + (ndocs - df + 0.5) / (df + 0.5));
        for (int i = 0; i < MAX_IDS; ++i)
            if (tf[i]) score[i] += idf * tf[i] * 2.2 / (tf[i] + 1.2 * (0.25 + 0.75 * dl[i] / (total / ndocs)));
    }
    model_hit kw[MAX_IDS];
    int nk = 0;
    for (int i = 0; i < MAX_IDS; ++i) if (score[i] > 0) { kw[nk].score = score[i]; snprintf(kw[nk++].id, 16, "r%d", i); }
    qsort(kw, nk, sizeof(*kw), cmp_model);
    if (nk > k) nk = k;
    for (int i = 0; i < nk; ++i) {
        double sc = (1 - ratio) * kw[i].score / kw[0].score;
        int j = 0;
        while (j < (int)(ratio > 0 ? vec->count : 0) && strcmp(hits[j].id, kw[i].id) != 0) ++j;
        if (j < (int)(ratio > 0 ? vec->count : 0)) { if (sc > hits[j].score) hits[j].score = sc; }
        else hits[nh++] = (model_hit){sc, {0}}, snprintf(hits[nh - 1].id, 16, "%s", kw[i].id);
    }
    qsort(hits, nh, sizeof(*hits), cmp_model);
    int want = nh < k ? nh : k;
    mt_results got = {0};
    ++hybrid_checks;
    mt_status s = mt_search_hybrid(db, "c", q, dim, query, ratio, k, &got);
    CHECK(s == MT_OK, "hybrid status %s", mt_status_name(s));
    if (s != MT_OK) return;
    CHECK((int)got.count == want, "hybrid count %zu want %d", got.count, want);
    for (int i = 0; i < want && i < (int)got.count; ++i) {
        double d = 1 - hits[i].score;
        if (d == 0) d = 0;
        /* IDs may swap only when two scores are equal within rounding. */
        int same = strcmp(got.hits[i].id, hits[i].id) == 0;
        CHECK(fabs(got.hits[i].distance - d) <= 1e-9 * (1 + fabs(d)), "hybrid distance %d: %.17g want %.17g", i, got.hits[i].distance, d);
        CHECK(same || fabs(got.hits[i].distance - d) <= 1e-12, "hybrid id %d: %s want %s", i, got.hits[i].id, hits[i].id);
    }
    mt_results_free(&got);
}

static const char *vocab[] = {"alpha", "beta", "gamma", "delta", "vector", "search", "Miltoast", "graph", "x1", "Z9"};
static void random_text(char *out, size_t cap) {
    size_t len = 0;
    int words = (int)rn(8);
    out[0] = 0;
    for (int w = 0; w < words; ++w) {
        const char *t = vocab[rn(10)];
        const char *sep = rn(3) ? " " : rn(2) ? ", " : "--";
        if (len + strlen(t) + 3 >= cap) break;
        len += (size_t)snprintf(out + len, cap - len, "%s%s", w ? sep : "", t);
    }
}

/* One scenario ------------------------------------------------------------ */
static long searches, exact_searches, hnsw_searches;
// @spec CORE-046, CORE-047, CORE-051, CORE-052
static void scenario(int big) {
    mt_options o = random_options();
    if (big) o.features |= MT_FEATURE_PARTITION;
    const char *ff = getenv("FUZZ_FEATURES");
    if (ff) { o.features = (unsigned)strtoul(ff, NULL, 0); if (!(o.features & MT_FEATURE_PARTITION)) o.partitions = 0; }
    mt_metric metric = (mt_metric)rn(3);
    size_t dim = big ? 8 : rn(4) == 0 ? (size_t)(64 + rn(300)) : (size_t)(1 + rn(40));
    int dist = (int)rn(DIST_COUNT);
    if (getenv("FUZZ_DIST")) dist = atoi(getenv("FUZZ_DIST"));
    if (getenv("FUZZ_METRIC")) metric = (mt_metric)atoi(getenv("FUZZ_METRIC"));
    if (metric == MT_COSINE && (dist == DIST_DUP)) dist = DIST_GAUSS;
    mt_db *db = mt_new();
    ref_mt_db *ref = ref_mt_new();
    CHECK(mt_create_ex(db, "c", dim, metric, &o) == MT_OK, "create");
    CHECK(ref_mt_create(ref, "c", dim, metric) == MT_OK, "ref create");
    float *v = malloc(dim * sizeof(*v));
    int present[MAX_IDS] = {0};
    memset(has_text, 0, sizeof(has_text));
    int ops = big ? 9000 : 40 + (int)rn(300);
    int pool = big ? 100000 : MAX_IDS;
    char id[16];
    int exact = !(o.features & MT_FEATURE_HNSW);
    for (int op = 0; op < ops; ++op) {
        unsigned r = big ? (op < 8800 ? 0 : 9) : rn(10);
        unsigned who = big ? (unsigned)op : rn((unsigned)pool);
        snprintf(id, sizeof(id), "r%u", who);
        if (r <= 3) {
            make_vector(v, dim, dist);
            if (rn(20) == 0) v[rn((unsigned)dim)] = NAN;
            mt_status a = r == 3 && !big ? mt_replace(db, "c", id, v, dim) : mt_insert(db, "c", id, v, dim);
            mt_status b = r == 3 && !big ? ref_mt_replace(ref, "c", id, v, dim) : ref_mt_insert(ref, "c", id, v, dim);
            CHECK(a == b, "insert/replace %s: %s vs %s (features %#x)", id, mt_status_name(a), mt_status_name(b), o.features);
            if (a == MT_OK && who < MAX_IDS) present[who] = 1;
        } else if (r == 4) {
            bool da = false, dbb = false;
            mt_status a = mt_delete(db, "c", id, &da), b = ref_mt_delete(ref, "c", id, &dbb);
            CHECK(a == b && da == dbb, "delete %s", id);
            if (da && who < MAX_IDS) { present[who] = 0; has_text[who] = 0; }
        } else if (r == 5) {
            float *x = NULL, *y = NULL;
            size_t lx = 0, ly = 0;
            mt_status a = mt_get(db, "c", id, &x, &lx), b = ref_mt_get(ref, "c", id, &y, &ly);
            CHECK(a == b, "get status");
            if (a == MT_OK) CHECK(lx == ly && memcmp(x, y, lx * sizeof(float)) == 0, "get value");
            mt_vector_free(x);
            ref_mt_vector_free(y);
        } else if (r == 6 && (o.features & MT_FEATURE_HYBRID) && who < MAX_IDS) {
            char t[128];
            random_text(t, sizeof(t));
            mt_status a = mt_set_text(db, "c", id, t);
            CHECK(a == (present[who] ? MT_OK : MT_RECORD_NOT_FOUND), "set_text %s", mt_status_name(a));
            if (a == MT_OK) { snprintf(texts[who], sizeof(texts[who]), "%s", t); has_text[who] = 1; }
        } else {
            make_vector(v, dim, rn(4) ? dist : DIST_GAUSS);
            int k = big ? 10 : rn(5) == 0 ? (int)rn(80) : (int)rn(12);
            if (rn(30) == 0) k = 1001;
            mt_results a = {0}, b = {0};
            mt_status sa = mt_search(db, "c", v, dim, k, &a), sb = ref_mt_search(ref, "c", v, dim, k, &b);
            CHECK(sa == sb, "search status %s vs %s", mt_status_name(sa), mt_status_name(sb));
            if (sa == MT_OK) {
                ++searches;
                CHECK(a.count == b.count, "count %zu vs %zu (features %#x)", a.count, b.count, o.features);
                if (exact) {
                    ++exact_searches;
                    for (size_t i = 0; i < a.count && i < b.count; ++i)
                        CHECK(strcmp(a.hits[i].id, b.hits[i].id) == 0 && memcmp(&a.hits[i].distance, &b.hits[i].distance, sizeof(double)) == 0,
                              "exact hit %zu: %s %.17g vs %s %.17g (features %#x metric %d dist %d dim %zu)", i, a.hits[i].id, a.hits[i].distance, b.hits[i].id, b.hits[i].distance, o.features, metric, dist, dim);
                } else {
                    ++hnsw_searches;
                    mt_results all = {0};
                    ref_mt_search(ref, "c", v, dim, 1000, &all);
                    for (size_t i = 0; i < a.count; ++i) {
                        if (i) CHECK(a.hits[i - 1].distance < a.hits[i].distance || (a.hits[i - 1].distance == a.hits[i].distance && strcmp(a.hits[i - 1].id, a.hits[i].id) < 0), "hnsw order");
                        size_t j = 0;
                        while (j < all.count && strcmp(all.hits[j].id, a.hits[i].id) != 0) ++j;
                        /* The reference list holds at most 1000 hits, so a far hit can be outside it. */
                        if (j == all.count && all.count == 1000) CHECK(a.hits[i].distance >= all.hits[999].distance, "hnsw far distance %s", a.hits[i].id);
                        else CHECK(j < all.count && memcmp(&all.hits[j].distance, &a.hits[i].distance, sizeof(double)) == 0, "hnsw distance %s", a.hits[i].id);
                    }
                    ref_mt_results_free(&all);
                }
                if ((o.features & MT_FEATURE_HYBRID) && !big && k <= 1000) {
                    char t[128];
                    random_text(t, sizeof(t));
                    double ratio = rn(4) == 0 ? (double)rn(2) : rf();
                    mt_results vec = {0};
                    if (mt_search(db, "c", v, dim, k, &vec) == MT_OK) check_hybrid(db, present, v, dim, metric, t, ratio, k, &vec);
                    mt_results_free(&vec);
                }
            }
            mt_results_free(&a);
            ref_mt_results_free(&b);
        }
    }
    free(v);
    mt_free(db);
    ref_mt_free(ref);
}

#ifdef MT_LIBFUZZER
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    fz_data = data;
    fz_size = size;
    fz_pos = 0;
    scenario(0);
    if (failures) abort();
    return 0;
}
#else
int main(int argc, char **argv) {
    long iterations = argc > 1 ? atol(argv[1]) : 300;
    rng_state = argc > 2 ? strtoull(argv[2], NULL, 10) : 20261123;
    for (long i = 0; i < iterations; ++i) scenario(0);
    scenario(1); /* one large scenario that runs partitions in threads */
    printf("fuzz_diff: %ld scenarios, %ld searches (%ld exact, %ld hnsw), %ld hybrid checks, %ld failures\n", iterations + 1, searches, exact_searches, hnsw_searches, hybrid_checks, failures);
    return failures ? 1 : 0;
}
#endif
