/* Load test for the search feature switches.
 *
 * The test applies a long random mix of inserts, replaces, deletes, text
 * updates and searches to the reference collection and to each valid
 * combination of switches. After each operation, the statuses must agree.
 * Exact combinations must give the same search results as the reference, bit
 * for bit. At the end, HNSW combinations must have a recall@10 of 0.9 or more,
 * after many deletes and replaces. The program prints the time per operation.
 */
#include "miltoast.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define DIM 24
#define IDS 3000

static uint64_t rng = 0x2545f4914f6cdd1dULL;
static uint64_t next(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static double unit(void) { return (double)(next() >> 11) / 9007199254740992.0; }
static int valid_pair(unsigned f) { return !((f & MT_FEATURE_HNSW) && (f & MT_FEATURE_BLOCKED)); }
static void vec(float *v) {
    /* Clustered data with some exact duplicates. */
    int cluster = (int)(next() % 16);
    for (int i = 0; i < DIM; ++i) v[i] = (float)(sin(cluster * 7.0 + i) + (unit() - 0.5) * 0.4);
    if (next() % 20 == 0) for (int i = 0; i < DIM; ++i) v[i] = (float)(cluster + 1);
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

// @spec CORE-046, CORE-047, CORE-048, CORE-050
static void run_group(mt_metric metric, const unsigned *features, size_t nf, long ops) {
    mt_db *db = mt_new();
    char names[16][8];
    mt_options o = mt_reference_options();
    assert(mt_create_ex(db, "ref", DIM, metric, &o) == MT_OK);
    for (size_t c = 0; c < nf; ++c) {
        o = mt_reference_options();
        o.features = features[c];
        snprintf(names[c], sizeof(names[c]), "f%02x", features[c]);
        assert(mt_create_ex(db, names[c], DIM, metric, &o) == MT_OK);
    }
    double recall[16] = {0};
    int recall_n = 0;
    for (long op = 0; op < ops; ++op) {
        char id[16];
        snprintf(id, sizeof(id), "k%04u", (unsigned)(next() % IDS));
        float v[DIM];
        vec(v);
        int kind = (int)(next() % 100);
        if (kind < 70) {
            mt_status want = mt_insert(db, "ref", id, v, DIM);
            if (want == MT_RECORD_EXISTS) want = mt_replace(db, "ref", id, v, DIM);
            for (size_t c = 0; c < nf; ++c) {
                mt_status s = mt_insert(db, names[c], id, v, DIM);
                if (s == MT_RECORD_EXISTS) s = mt_replace(db, names[c], id, v, DIM);
                assert(s == want);
            }
        } else if (kind < 85) {
            bool dr = false, d = false;
            assert(mt_delete(db, "ref", id, &dr) == MT_OK);
            for (size_t c = 0; c < nf; ++c) { assert(mt_delete(db, names[c], id, &d) == MT_OK); assert(d == dr); }
        } else if (kind < 92) {
            char text[64];
            snprintf(text, sizeof(text), "word%u word%u common", (unsigned)(next() % 50), (unsigned)(next() % 50));
            for (size_t c = 0; c < nf; ++c) {
                mt_status s = mt_set_text(db, names[c], id, text);
                assert(s == MT_OK || s == MT_FEATURE_DISABLED || s == MT_RECORD_NOT_FOUND);
            }
        } else {
            int k = 1 + (int)(next() % 20);
            mt_results ref = {0};
            assert(mt_search(db, "ref", v, DIM, k, &ref) == MT_OK);
            int measure = op > ops / 2;
            for (size_t c = 0; c < nf; ++c) {
                mt_results got = {0};
                assert(mt_search(db, names[c], v, DIM, k, &got) == MT_OK);
                assert(got.count == ref.count);
                if (!(features[c] & MT_FEATURE_HNSW)) {
                    for (size_t i = 0; i < got.count; ++i)
                        assert(!strcmp(got.hits[i].id, ref.hits[i].id) &&
                               !memcmp(&got.hits[i].distance, &ref.hits[i].distance, sizeof(double)));
                } else if (measure && ref.count) {
                    size_t hit = 0;
                    for (size_t i = 0; i < got.count; ++i) hit += got.hits[i].distance <= ref.hits[ref.count - 1].distance;
                    recall[c] += (double)hit / (double)ref.count;
                }
                if (features[c] & MT_FEATURE_HYBRID) {
                    mt_results h = {0};
                    assert(mt_search_hybrid(db, names[c], v, DIM, "common word7", 0.5, k, &h) == MT_OK);
                    for (size_t i = 1; i < h.count; ++i) assert(h.hits[i - 1].distance <= h.hits[i].distance);
                    mt_results_free(&h);
                }
                mt_results_free(&got);
            }
            recall_n += measure && ref.count;
            mt_results_free(&ref);
        }
    }
    for (size_t c = 0; c < nf; ++c)
        if ((features[c] & MT_FEATURE_HNSW) && recall_n) {
            double r = recall[c] / recall_n;
            if (r < 0.9) { fprintf(stderr, "metric %d features %#x recall %.3f\n", metric, features[c], r); abort(); }
        }
    mt_free(db);
}

int main(int argc, char **argv) {
    long ops = argc > 1 ? atol(argv[1]) : 1500;
    double t0 = now();
    long total = 0;
    for (int metric = MT_L2; metric <= MT_IP; ++metric) {
        unsigned group[15];
        size_t ng = 0;
        for (unsigned f = 1; f <= MT_FEATURE_ALL; ++f) {
            if (!valid_pair(f)) continue;
            group[ng++] = f;
            if (ng == 15) { run_group((mt_metric)metric, group, ng, ops); total += ops * 16; ng = 0; }
        }
        if (ng) { run_group((mt_metric)metric, group, ng, ops); total += ops * (long)(ng + 1); }
    }
    double t = now() - t0;
    printf("test_load: %ld operations over 96 combinations x 3 metrics in %.1f s (%.1f us per operation): pass\n", total, t, t * 1e6 / (double)total);
    return 0;
}
