#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "miltoast.h"
#include "miltoast_snapshot.h"
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_COLLECTIONS 16
#define MAX_RECORDS 100000
#define MAX_PAYLOAD ((size_t)536870912)
#define BUCKETS 262144

typedef struct { char *id; float *vector; size_t next; } record;
/* Per-record data for the optional features, indexed by record slot. */
typedef struct { double norm2, norm, qnorm, qerr; float scale; } aux_t;
typedef struct { uint32_t *links; uint8_t level, graph; } hnode;
typedef struct { int64_t entry; int max_level; size_t size; } hgraph;
typedef struct text_index text_index;
typedef struct {
    uint64_t *visited; size_t vwords;
    struct hpair_s *cand; size_t ncand, ccap;
    struct hpair_s *res; size_t nres, rcap;
} hscratch_t;
typedef struct {
    char *name; size_t dimension, count, capacity; mt_metric metric; record *records; size_t *buckets;
    mt_options opts;
    aux_t *aux;       /* any feature except HYBRID alone */
    int8_t *codes;    /* INT8: capacity * dimension codes */
    float *slab;      /* BLOCKED without INT8: contiguous copy of the vectors */
    hnode *nodes;     /* HNSW */
    hgraph graphs[64];
    hscratch_t scratch;
    text_index *text; /* HYBRID */
} collection;
struct mt_db { collection collections[MAX_COLLECTIONS]; size_t count, payload; };

static int valid_text(const char *s) {
    if (!s) return 0;
    size_t i = 0;
    for (; i <= 128 && s[i]; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
    }
    return i > 0 && i <= 128;
}
static char *copy_text(const char *s) {
    size_t len = strlen(s) + 1;
    char *p = malloc(len);
    if (p) memcpy(p, s, len);
    return p;
}
static collection *find_collection(mt_db *db, const char *name) {
    for (size_t i = 0; i < db->count; ++i)
        if (strcmp(db->collections[i].name, name) == 0) return &db->collections[i];
    return NULL;
}
static size_t bucket(const char *id) {
    size_t hash = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)id; *p; ++p) hash = (hash ^ *p) * 1099511628211ULL;
    return hash % BUCKETS;
}
static size_t find_record(const collection *c, const char *id) {
    if (!c->buckets) return c->count;
    for (size_t slot = c->buckets[bucket(id)]; slot; slot = c->records[slot - 1].next)
        if (strcmp(c->records[slot - 1].id, id) == 0) return slot - 1;
    return c->count;
}
static mt_status named(mt_db *db, const char *name, collection **out) {
    if (!valid_text(name)) return MT_INVALID_NAME;
    *out = find_collection(db, name);
    return *out ? MT_OK : MT_COLLECTION_NOT_FOUND;
}
static mt_status vector_status(const collection *c, const float *v, size_t n) {
    if (n != c->dimension || !v) return MT_DIMENSION_MISMATCH;
    double norm = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!isfinite(v[i])) return MT_NON_FINITE_VECTOR;
        double a = v[i];
        norm += a * a;
    }
    return c->metric == MT_COSINE && norm == 0 ? MT_ZERO_NORM : MT_OK;
}

#include "mt_kernels.c"
#include "mt_flat.c"
#include "mt_hnsw.c"
#include "mt_hybrid.c"

/* Default features for mt_create, chosen by the combination benchmark
 * (docs/reports/feature-combinations.md). */
#define MT_DEFAULT_FEATURES (MT_FEATURE_INT8 | MT_FEATURE_SIMD)

mt_options mt_reference_options(void) { return (mt_options){0}; }
mt_options mt_default_options(void) { return (mt_options){.features=MT_DEFAULT_FEATURES}; }
// @spec CORE-044
mt_status mt_options_check(const mt_options *o) {
    if (!o || (o->features & ~MT_FEATURE_ALL)) return MT_INVALID_OPTIONS;
    /* Invalid pair: blocked mode tiles a linear scan, HNSW has no linear scan. */
    if ((o->features & MT_FEATURE_HNSW) && (o->features & MT_FEATURE_BLOCKED)) return MT_INVALID_OPTIONS;
    if (o->partitions && (!(o->features & MT_FEATURE_PARTITION) || o->partitions < 2 || o->partitions > 64)) return MT_INVALID_OPTIONS;
    if (o->hnsw_m && (o->hnsw_m < 4 || o->hnsw_m > MT_HNSW_MAX_M)) return MT_INVALID_OPTIONS;
    if (o->hnsw_ef_construction && (o->hnsw_ef_construction < 8 || o->hnsw_ef_construction > 4096)) return MT_INVALID_OPTIONS;
    if (o->hnsw_ef_search > 4096) return MT_INVALID_OPTIONS;
    return MT_OK;
}
static mt_options normalized(const mt_options *o) {
    mt_options n = *o;
    if ((n.features & MT_FEATURE_PARTITION) && !n.partitions) n.partitions = 4;
    if (!n.hnsw_m) n.hnsw_m = 16;
    if (!n.hnsw_ef_construction) n.hnsw_ef_construction = 200;
    if (!n.hnsw_ef_search) n.hnsw_ef_search = 64;
    return n;
}
static unsigned vector_features(const collection *c) { return c->opts.features & ~MT_FEATURE_HYBRID; }

/* Grow the per-record feature arrays to `cap` slots. */
static int features_reserve(collection *c, size_t cap) {
    size_t old = c->capacity, n = c->dimension;
    if (vector_features(c)) {
        aux_t *a = realloc(c->aux, cap * sizeof(*a));
        if (!a) return 0;
        c->aux = a;
    }
    if (c->opts.features & MT_FEATURE_INT8) {
        int8_t *g = realloc(c->codes, cap * n);
        if (!g) return 0;
        c->codes = g;
    }
    if ((c->opts.features & MT_FEATURE_BLOCKED) && !(c->opts.features & MT_FEATURE_INT8)) {
        float *g = realloc(c->slab, cap * n * sizeof(*g));
        if (!g) return 0;
        c->slab = g;
    }
    if (c->opts.features & MT_FEATURE_HNSW) {
        hnode *g = realloc(c->nodes, cap * sizeof(*g));
        if (!g) return 0;
        memset(g + old, 0, (cap - old) * sizeof(*g));
        c->nodes = g;
    }
    if (c->text && !text_reserve(c->text, old, cap)) return 0;
    return 1;
}
/* Compute norms, int8 codes and the blocked copy for one slot. */
static void features_store(collection *c, size_t slot) {
    if (!vector_features(c)) return;
    const float *v = c->records[slot].vector;
    size_t n = c->dimension;
    aux_t *a = &c->aux[slot];
    double n2 = 0, mx = 0;
    for (size_t i = 0; i < n; ++i) { n2 += (double)v[i] * v[i]; if (fabs(v[i]) > mx) mx = fabs(v[i]); }
    *a = (aux_t){.norm2=n2, .norm=sqrt(n2)};
    if (c->codes) {
        int8_t *code = c->codes + slot * n;
        float scale = (float)(mx / 127);
        double e2 = 0, h2 = 0;
        for (size_t i = 0; i < n; ++i) {
            double r = scale > 0 ? nearbyint(v[i] / (double)scale) : 0;
            if (r > 127) r = 127;
            if (r < -127) r = -127;
            code[i] = (int8_t)r;
            double hat = (double)scale * code[i], d = v[i] - hat;
            e2 += d * d;
            h2 += hat * hat;
        }
        a->scale = scale;
        a->qerr = sqrt(e2);
        a->qnorm = sqrt(h2);
    }
    if (c->slab) memcpy(c->slab + slot * n, v, n * sizeof(float));
}
static void features_free(collection *c) {
    if (c->nodes) for (size_t j = 0; j < c->count; ++j) free(c->nodes[j].links);
    free(c->nodes);
    free(c->aux);
    free(c->codes);
    free(c->slab);
    hs_free(&c->scratch);
    text_free(c->text, c->capacity);
}
static void bucket_unlink(collection *c, size_t i) {
    size_t *p = &c->buckets[bucket(c->records[i].id)];
    while (*p != i + 1) p = &c->records[*p - 1].next;
    *p = c->records[i].next;
}
static void bucket_move(collection *c, size_t from, size_t to) {
    size_t *p = &c->buckets[bucket(c->records[from].id)];
    while (*p != from + 1) p = &c->records[*p - 1].next;
    *p = to + 1;
}

// @spec CORE-001, CORE-012, CORE-032, CORE-038
mt_db *mt_new(void) { return calloc(1, sizeof(mt_db)); }
void mt_free(mt_db *db) {
    if (!db) return;
    for (size_t i = 0; i < db->count; ++i) {
        collection *c = &db->collections[i];
        for (size_t j = 0; j < c->count; ++j) {
            free(c->records[j].id);
            free(c->records[j].vector);
        }
        features_free(c);
        free(c->records);
        free(c->buckets);
        free(c->name);
    }
    free(db);
}
const char *mt_status_name(mt_status s) {
    static const char *names[] = {"OK", "INVALID_NAME", "INVALID_DIMENSION", "INVALID_METRIC", "COLLECTION_EXISTS", "COLLECTION_NOT_FOUND", "INVALID_ID", "DIMENSION_MISMATCH", "NON_FINITE_VECTOR", "ZERO_NORM", "INVALID_K", "RECORD_EXISTS", "RECORD_NOT_FOUND", "CAPACITY_EXCEEDED", "OUT_OF_MEMORY", "INVALID_OPTIONS", "FEATURE_DISABLED", "INVALID_TEXT"};
    return (unsigned)s < sizeof(names)/sizeof(names[0]) ? names[s] : "UNKNOWN";
}
// @spec CORE-001, CORE-002, CORE-003, CORE-004, CORE-005, CORE-032, CORE-040
mt_status mt_create(mt_db *db, const char *name, size_t dimension, mt_metric metric) {
    mt_options o = mt_default_options();
    return mt_create_ex(db, name, dimension, metric, &o);
}
// @spec CORE-044, CORE-045
mt_status mt_create_ex(mt_db *db, const char *name, size_t dimension, mt_metric metric, const mt_options *options) {
    if (!valid_text(name)) return MT_INVALID_NAME;
    if (dimension < 1 || dimension > 4096) return MT_INVALID_DIMENSION;
    if (metric != MT_L2 && metric != MT_COSINE && metric != MT_IP) return MT_INVALID_METRIC;
    mt_status s = mt_options_check(options);
    if (s != MT_OK) return s;
    if (find_collection(db, name)) return MT_COLLECTION_EXISTS;
    if (db->count == MAX_COLLECTIONS) return MT_CAPACITY_EXCEEDED;
    char *owned = copy_text(name);
    if (!owned) return MT_OUT_OF_MEMORY;
    collection c = {.name=owned, .dimension=dimension, .metric=metric, .opts=normalized(options)};
    if (c.opts.features & MT_FEATURE_HYBRID) {
        c.text = calloc(1, sizeof(*c.text));
        if (!c.text) { free(owned); return MT_OUT_OF_MEMORY; }
    }
    for (size_t g = 0; g < 64; ++g) c.graphs[g] = (hgraph){.entry=-1, .max_level=-1};
    db->collections[db->count++] = c;
    return MT_OK;
}
// @spec CORE-045
mt_status mt_collection_options(mt_db *db, const char *name, mt_options *options) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if (!options) return MT_INVALID_OPTIONS;
    *options = c->opts;
    return MT_OK;
}
// @spec CORE-048
static mt_status mutation(mt_db *db, const char *name, const char *id, const float *v, size_t n, bool replace) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if (!valid_text(id)) return MT_INVALID_ID;
    if ((s = vector_status(c, v, n)) != MT_OK) return s;
    size_t index = find_record(c, id);
    if (replace ? index == c->count : index != c->count) return replace ? MT_RECORD_NOT_FOUND : MT_RECORD_EXISTS;
    size_t bytes = c->dimension * sizeof(float); /* dimension capped at 4096 */
    if (!replace && (c->count >= MAX_RECORDS || bytes > MAX_PAYLOAD - db->payload)) return MT_CAPACITY_EXCEEDED;
    float *owned = malloc(bytes);
    if (!owned) return MT_OUT_OF_MEMORY;
    memcpy(owned, v, bytes);
    int hnsw = (c->opts.features & MT_FEATURE_HNSW) != 0;
    hplan plan;
    if (replace) {
        /* Plan the new graph links before any state changes. */
        if (hnsw && !hnsw_plan(c, owned, id, (uint32_t)index, &plan)) { free(owned); return MT_OUT_OF_MEMORY; }
        free(c->records[index].vector);
        c->records[index].vector = owned;
        features_store(c, index);
        if (hnsw) { hnsw_unlink(c, (uint32_t)index); hnsw_link(c, (uint32_t)index, &plan); }
        return MT_OK;
    }
    char *owned_id = copy_text(id);
    if (!owned_id) { free(owned); return MT_OUT_OF_MEMORY; }
    if (c->count == c->capacity) {
        size_t capacity = c->capacity ? c->capacity * 2 : 16;
        if (capacity > MAX_RECORDS) capacity = MAX_RECORDS;
        if (!features_reserve(c, capacity)) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
        record *records = realloc(c->records, capacity * sizeof(*records));
        if (!records) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
        c->records = records;
        c->capacity = capacity;
    }
    if (!c->buckets) {
        c->buckets = calloc(BUCKETS, sizeof(*c->buckets));
        if (!c->buckets) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
    }
    uint32_t *links = NULL;
    if (hnsw) {
        if (!hnsw_plan(c, owned, id, UINT32_MAX, &plan)) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
        links = calloc(links_words(c, plan.level), sizeof(*links));
        if (!links) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
    }
    size_t b = bucket(id), slot = c->count;
    c->records[slot] = (record){.id=owned_id, .vector=owned, .next=c->buckets[b]};
    c->buckets[b] = ++c->count;
    db->payload += bytes;
    features_store(c, slot);
    if (hnsw) { c->nodes[slot].links = links; hnsw_link(c, (uint32_t)slot, &plan); }
    return MT_OK;
}
// @spec CORE-006, CORE-007, CORE-008, CORE-009, CORE-010, CORE-011, CORE-012, CORE-013, CORE-015, CORE-016, CORE-017, CORE-018, CORE-033, CORE-034, CORE-037, CORE-038, CORE-040
mt_status mt_insert(mt_db *db, const char *name, const char *id, const float *v, size_t n) { return mutation(db, name, id, v, n, false); }
// @spec CORE-019, CORE-020, CORE-036
mt_status mt_replace(mt_db *db, const char *name, const char *id, const float *v, size_t n) { return mutation(db, name, id, v, n, true); }
// @spec CORE-014, CORE-021, CORE-022, CORE-040
mt_status mt_get(mt_db *db, const char *name, const char *id, float **out, size_t *length) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if (!valid_text(id)) return MT_INVALID_ID;
    if (!out || !length) return MT_INVALID_DIMENSION;
    size_t index = find_record(c, id);
    if (index == c->count) return MT_RECORD_NOT_FOUND;
    size_t bytes = c->dimension * sizeof(float);
    float *copy = malloc(bytes);
    if (!copy) return MT_OUT_OF_MEMORY;
    memcpy(copy, c->records[index].vector, bytes);
    *out = copy;
    *length = c->dimension;
    return MT_OK;
}
void mt_vector_free(float *v) { free(v); }
// @spec CORE-012, CORE-023, CORE-024, CORE-035, CORE-040
mt_status mt_delete(mt_db *db, const char *name, const char *id, bool *deleted) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if (!valid_text(id)) return MT_INVALID_ID;
    if (!deleted) return MT_INVALID_ID;
    size_t i = find_record(c, id);
    *deleted = i != c->count;
    if (!*deleted) return MT_OK;
    /* Swap-remove: the last record moves into slot i. Search order and
     * snapshot order do not depend on slots. */
    size_t last = c->count - 1, n = c->dimension;
    if (c->nodes) {
        hnsw_unlink(c, (uint32_t)i);
        free(c->nodes[i].links);
        c->nodes[i].links = NULL;
        if (i != last) { hnsw_rename(c, (uint32_t)last, (uint32_t)i); c->nodes[i] = c->nodes[last]; c->nodes[last].links = NULL; }
    }
    if (c->text) {
        doc_clear(c->text, (uint32_t)i);
        if (i != last) doc_rename(c->text, (uint32_t)last, (uint32_t)i);
    }
    bucket_unlink(c, i);
    free(c->records[i].id);
    free(c->records[i].vector);
    if (i != last) {
        bucket_move(c, last, i);
        c->records[i] = c->records[last];
        if (c->aux) c->aux[i] = c->aux[last];
        if (c->codes) memcpy(c->codes + i * n, c->codes + last * n, n);
        if (c->slab) memcpy(c->slab + i * n, c->slab + last * n, n * sizeof(float));
    }
    --c->count;
    db->payload -= c->dimension * sizeof(float);
    return MT_OK;
}
static double distance(const collection *c, const float *q, const float *v) {
    double sum = 0, qnorm = 0, vnorm = 0;
    for (size_t i = 0; i < c->dimension; ++i) {
        double a = q[i], b = v[i];
        if (c->metric == MT_L2) { double delta = a - b; sum += delta * delta; }
        else { sum += a * b; if (c->metric == MT_COSINE) { qnorm += a * a; vnorm += b * b; } }
    }
    if (c->metric == MT_IP) return -sum;
    if (c->metric == MT_COSINE) {
        double ratio = sum / (sqrt(qnorm) * sqrt(vnorm));
        if (ratio > 1) ratio = 1;
        if (ratio < -1) ratio = -1;
        return 1 - ratio;
    }
    return sum;
}
static int compare_hits(const void *a, const void *b) {
    const mt_hit *x = a, *y = b;
    if (x->distance < y->distance) return -1;
    if (x->distance > y->distance) return 1;
    return strcmp(x->id, y->id);
}
static mt_status search_collection(const collection *c, const float *q, size_t k, mt_results *out);
static mt_status reference_search(const collection *c, const float *q, size_t k, mt_results *out);
// @spec CORE-006, CORE-009, CORE-010, CORE-011, CORE-016, CORE-025, CORE-026, CORE-027, CORE-028, CORE-029, CORE-030, CORE-031, CORE-039, CORE-040
mt_status mt_search(mt_db *db, const char *name, const float *q, size_t n, int k, mt_results *out) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if ((s = vector_status(c, q, n)) != MT_OK) return s;
    if (k < 0 || k > 1000 || !out) return MT_INVALID_K;
    if (!k || !c->count) { *out = (mt_results){0}; return MT_OK; }
    return search_collection(c, q, (size_t)k, out);
}
static mt_status reference_search(const collection *c, const float *q, size_t k, mt_results *out) {
    mt_hit *hits = calloc(c->count, sizeof(*hits));
    if (!hits) return MT_OUT_OF_MEMORY;
    size_t i = 0;
    for (; i < c->count; ++i) {
        hits[i].id = copy_text(c->records[i].id);
        if (!hits[i].id) break;
        hits[i].distance = distance(c, q, c->records[i].vector);
        if (hits[i].distance == 0) hits[i].distance = 0; /* normalize negative zero */
    }
    if (i != c->count) {
        for (size_t j = 0; j < i; ++j) free(hits[j].id);
        free(hits);
        return MT_OUT_OF_MEMORY;
    }
    qsort(hits, c->count, sizeof(*hits), compare_hits);
    *out = (mt_results){.hits=hits, .count=k < c->count ? k : c->count};
    /* Results retain the full sorted array so callers free every ID. */
    for (size_t j = out->count; j < c->count; ++j) free(hits[j].id);
    return MT_OK;
}
// @spec CORE-046, CORE-047
static mt_status search_collection(const collection *c, const float *q, size_t k, mt_results *out) {
    unsigned f = vector_features(c);
    if (f & MT_FEATURE_HNSW) return hnsw_search(c, q, k, out);
    if (f) return flat_search(c, q, k, out);
    return reference_search(c, q, k, out);
}

// @spec CORE-050
mt_status mt_set_text(mt_db *db, const char *name, const char *id, const char *text) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if (!valid_text(id)) return MT_INVALID_ID;
    if (!c->text) return MT_FEATURE_DISABLED;
    if (!valid_doc_text(text)) return MT_INVALID_TEXT;
    size_t index = find_record(c, id);
    if (index == c->count) return MT_RECORD_NOT_FOUND;
    return text_set(c->text, (uint32_t)index, text);
}

typedef struct { double score; const char *id; } merged_hit;
static int cmp_merged(const void *a, const void *b) {
    const merged_hit *x = a, *y = b;
    if (x->score > y->score) return -1;
    if (x->score < y->score) return 1;
    return strcmp(x->id, y->id);
}
// @spec CORE-051, CORE-052
mt_status mt_search_hybrid(mt_db *db, const char *name, const float *q, size_t n, const char *text, double ratio, int k, mt_results *out) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if (!c->text) return MT_FEATURE_DISABLED;
    if ((s = vector_status(c, q, n)) != MT_OK) return s;
    if (k < 0 || k > 1000 || !out) return MT_INVALID_K;
    if (!valid_doc_text(text)) return MT_INVALID_TEXT;
    if (!(ratio >= 0 && ratio <= 1)) return MT_INVALID_OPTIONS;
    if (!k || !c->count) { *out = (mt_results){0}; return MT_OK; }
    mt_results vec = {0};
    kw_hit *kw = NULL;
    size_t nkw = 0;
    if (ratio > 0 && (s = search_collection(c, q, (size_t)k, &vec)) != MT_OK) return s;
    if (ratio < 1 && (s = text_search(c, text, (size_t)k, &kw, &nkw)) != MT_OK) { mt_results_free(&vec); return s; }
    merged_hit *m = malloc((vec.count + nkw + 1) * sizeof(*m));
    if (!m) { mt_results_free(&vec); free(kw); return MT_OUT_OF_MEMORY; }
    size_t nm = 0;
    for (size_t i = 0; i < vec.count; ++i) m[nm++] = (merged_hit){ratio * vector_score(c->metric, vec.hits[i].distance), vec.hits[i].id};
    double best = nkw ? kw[0].score : 1;
    for (size_t i = 0; i < nkw; ++i) {
        double sc = (1 - ratio) * kw[i].score / best;
        const char *id = c->records[kw[i].slot].id;
        size_t j = 0;
        while (j < vec.count && strcmp(m[j].id, id) != 0) ++j;
        if (j < vec.count) { if (sc > m[j].score) m[j].score = sc; }
        else m[nm++] = (merged_hit){sc, id};
    }
    qsort(m, nm, sizeof(*m), cmp_merged);
    size_t count = nm < (size_t)k ? nm : (size_t)k;
    mt_hit *hits = calloc(count ? count : 1, sizeof(*hits));
    s = hits ? MT_OK : MT_OUT_OF_MEMORY;
    for (size_t i = 0; s == MT_OK && i < count; ++i) {
        hits[i].id = copy_text(m[i].id);
        hits[i].distance = 1 - m[i].score;
        if (hits[i].distance == 0) hits[i].distance = 0;
        if (!hits[i].id) {
            for (size_t j = 0; j < i; ++j) free(hits[j].id);
            free(hits);
            s = MT_OUT_OF_MEMORY;
        }
    }
    free(m); free(kw); mt_results_free(&vec);
    if (s == MT_OK) *out = (mt_results){.hits=hits, .count=count};
    return s;
}
void mt_results_free(mt_results *r) {
    if (!r) return;
    for (size_t i = 0; i < r->count; ++i) free(r->hits[i].id);
    free(r->hits);
    *r = (mt_results){0};
}

_Static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128, "snapshot codec requires binary32 float");

typedef struct { uint8_t *data; size_t length, capacity; } snapshot_writer;
typedef struct { const uint8_t *data; size_t length, offset; } snapshot_reader;

static mt_status snapshot_write(snapshot_writer *w, const void *data, size_t length) {
    if (length > SIZE_MAX - w->length) return MT_OUT_OF_MEMORY;
    size_t needed = w->length + length;
    if (needed > w->capacity) {
        size_t capacity = w->capacity ? w->capacity : 64;
        while (capacity < needed) {
            if (capacity > SIZE_MAX / 2) { capacity = needed; break; }
            capacity *= 2;
        }
        uint8_t *grown = realloc(w->data, capacity);
        if (!grown) return MT_OUT_OF_MEMORY;
        w->data = grown;
        w->capacity = capacity;
    }
    memcpy(w->data + w->length, data, length);
    w->length = needed;
    return MT_OK;
}
static mt_status snapshot_u32(snapshot_writer *w, uint32_t value) {
    uint8_t bytes[] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24)};
    return snapshot_write(w, bytes, sizeof(bytes));
}
static int compare_collection_ptrs(const void *a, const void *b) {
    const collection *x = *(const collection *const *)a;
    const collection *y = *(const collection *const *)b;
    return strcmp(x->name, y->name);
}
static int compare_record_ptrs(const void *a, const void *b) {
    const record *x = *(const record *const *)a;
    const record *y = *(const record *const *)b;
    return strcmp(x->id, y->id);
}
static mt_status snapshot_text(snapshot_writer *w, const char *text) {
    size_t length = strlen(text);
    mt_status status = snapshot_u32(w, (uint32_t)length);
    if (status != MT_OK) return status;
    return snapshot_write(w, text, length);
}

/* @spec CORE-041 */
bool mt_snapshot_encode(const mt_db *db, uint8_t **out, size_t *length) {
    if (!out || !length) return false;
    *out = NULL;
    *length = 0;
    if (!db) return false;
    snapshot_writer w = {0};
    static const uint8_t magic[] = "MTSNP001";
    mt_status status = snapshot_write(&w, magic, sizeof(magic) - 1);
    if (status == MT_OK) status = snapshot_u32(&w, (uint32_t)db->count);
    const collection *collections[MAX_COLLECTIONS];
    for (size_t i = 0; status == MT_OK && i < db->count; ++i) collections[i] = &db->collections[i];
    if (status == MT_OK) qsort(collections, db->count, sizeof(collections[0]), compare_collection_ptrs);
    for (size_t i = 0; status == MT_OK && i < db->count; ++i) {
        const collection *c = collections[i];
        status = snapshot_text(&w, c->name);
        if (status == MT_OK) status = snapshot_u32(&w, (uint32_t)c->dimension);
        uint8_t metric = (uint8_t)c->metric;
        if (status == MT_OK) status = snapshot_write(&w, &metric, sizeof(metric));
        if (status == MT_OK) status = snapshot_u32(&w, (uint32_t)c->count);
        const record **records = NULL;
        if (status == MT_OK && c->count) {
            records = malloc(c->count * sizeof(*records));
            if (!records) status = MT_OUT_OF_MEMORY;
        }
        for (size_t j = 0; status == MT_OK && j < c->count; ++j) records[j] = &c->records[j];
        if (status == MT_OK && c->count > 1) qsort(records, c->count, sizeof(records[0]), compare_record_ptrs);
        for (size_t j = 0; status == MT_OK && j < c->count; ++j) {
            const record *r = records[j];
            status = snapshot_text(&w, r->id);
            for (size_t k = 0; status == MT_OK && k < c->dimension; ++k) {
                uint32_t bits;
                memcpy(&bits, &r->vector[k], sizeof(bits));
                status = snapshot_u32(&w, bits);
            }
        }
        free(records);
    }
    if (status != MT_OK) { free(w.data); return false; }
    *out = w.data;
    *length = w.length;
    return true;
}

static bool snapshot_read(snapshot_reader *r, void *out, size_t length) {
    if (length > r->length - r->offset) return false;
    memcpy(out, r->data + r->offset, length);
    r->offset += length;
    return true;
}
static bool snapshot_read_u32(snapshot_reader *r, uint32_t *value) {
    uint8_t bytes[4];
    if (!snapshot_read(r, bytes, sizeof(bytes))) return false;
    *value = (uint32_t)bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
    return true;
}
static char *snapshot_read_text(snapshot_reader *r) {
    uint32_t length;
    if (!snapshot_read_u32(r, &length) || length == 0 || length > 128 || length > r->length - r->offset) return NULL;
    if (memchr(r->data + r->offset, 0, length)) return NULL;
    char *text = malloc((size_t)length + 1);
    if (!text) return NULL;
    memcpy(text, r->data + r->offset, length);
    text[length] = 0;
    r->offset += length;
    if (!valid_text(text)) { free(text); return NULL; }
    return text;
}

/* @spec CORE-042, CORE-043 */
mt_db *mt_snapshot_decode(const uint8_t *data, size_t length) {
    static const uint8_t magic[] = "MTSNP001";
    snapshot_reader r = {.data=data, .length=length};
    uint8_t header[sizeof(magic) - 1];
    uint32_t count;
    if (!data || !snapshot_read(&r, header, sizeof(header)) || memcmp(header, magic, sizeof(header)) != 0 || !snapshot_read_u32(&r, &count) || count > MAX_COLLECTIONS) return NULL;
    mt_db *db = mt_new();
    if (!db) return NULL;
    char previous_name[129] = {0};
    for (uint32_t i = 0; i < count; ++i) {
        char *name = snapshot_read_text(&r);
        uint32_t dimension, records;
        uint8_t metric;
        if (!name || (i && strcmp(previous_name, name) >= 0) || !snapshot_read_u32(&r, &dimension) || !snapshot_read(&r, &metric, sizeof(metric)) || !snapshot_read_u32(&r, &records) || records > MAX_RECORDS || metric > MT_IP || mt_create(db, name, dimension, (mt_metric)metric) != MT_OK) {
            free(name); mt_free(db); return NULL;
        }
        memcpy(previous_name, name, strlen(name) + 1);
        free(name);
        char previous_id[129] = {0};
        for (uint32_t j = 0; j < records; ++j) {
            char *id = snapshot_read_text(&r);
            if (!id || (j && strcmp(previous_id, id) >= 0)) { free(id); mt_free(db); return NULL; }
            memcpy(previous_id, id, strlen(id) + 1);
            float vector[4096];
            bool complete = true;
            for (uint32_t k = 0; k < dimension; ++k) {
                uint32_t bits;
                if (!snapshot_read_u32(&r, &bits)) { complete = false; break; }
                memcpy(&vector[k], &bits, sizeof(bits));
            }
            mt_status status = complete ? mt_insert(db, previous_name, id, vector, dimension) : MT_DIMENSION_MISMATCH;
            free(id);
            if (status != MT_OK) { mt_free(db); return NULL; }
        }
    }
    if (r.offset != r.length) { mt_free(db); return NULL; }
    return db;
}
