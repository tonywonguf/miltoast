#include "miltoast.h"
#include "miltoast_snapshot.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MAX_COLLECTIONS 16
#define MAX_RECORDS 100000
#define MAX_PAYLOAD ((size_t)536870912)
#define BUCKETS 262144

typedef struct { char *id; float *vector; size_t next; } record;
typedef struct { char *name; size_t dimension, count, capacity; mt_metric metric; record *records; size_t *buckets; } collection;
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
        free(c->records);
        free(c->buckets);
        free(c->name);
    }
    free(db);
}
const char *mt_status_name(mt_status s) {
    static const char *names[] = {"OK", "INVALID_NAME", "INVALID_DIMENSION", "INVALID_METRIC", "COLLECTION_EXISTS", "COLLECTION_NOT_FOUND", "INVALID_ID", "DIMENSION_MISMATCH", "NON_FINITE_VECTOR", "ZERO_NORM", "INVALID_K", "RECORD_EXISTS", "RECORD_NOT_FOUND", "CAPACITY_EXCEEDED", "OUT_OF_MEMORY"};
    return (unsigned)s < sizeof(names)/sizeof(names[0]) ? names[s] : "UNKNOWN";
}
// @spec CORE-001, CORE-002, CORE-003, CORE-004, CORE-005, CORE-032, CORE-040
mt_status mt_create(mt_db *db, const char *name, size_t dimension, mt_metric metric) {
    if (!valid_text(name)) return MT_INVALID_NAME;
    if (dimension < 1 || dimension > 4096) return MT_INVALID_DIMENSION;
    if (metric != MT_L2 && metric != MT_COSINE && metric != MT_IP) return MT_INVALID_METRIC;
    if (find_collection(db, name)) return MT_COLLECTION_EXISTS;
    if (db->count == MAX_COLLECTIONS) return MT_CAPACITY_EXCEEDED;
    char *owned = copy_text(name);
    if (!owned) return MT_OUT_OF_MEMORY;
    db->collections[db->count++] = (collection){.name=owned, .dimension=dimension, .metric=metric};
    return MT_OK;
}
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
    if (replace) {
        free(c->records[index].vector);
        c->records[index].vector = owned;
        return MT_OK;
    }
    char *owned_id = copy_text(id);
    if (!owned_id) { free(owned); return MT_OUT_OF_MEMORY; }
    if (c->count == c->capacity) {
        size_t capacity = c->capacity ? c->capacity * 2 : 16;
        if (capacity > MAX_RECORDS) capacity = MAX_RECORDS;
        record *records = realloc(c->records, capacity * sizeof(*records));
        if (!records) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
        c->records = records;
        c->capacity = capacity;
    }
    if (!c->buckets) {
        c->buckets = calloc(BUCKETS, sizeof(*c->buckets));
        if (!c->buckets) { free(owned); free(owned_id); return MT_OUT_OF_MEMORY; }
    }
    size_t b = bucket(id);
    c->records[c->count] = (record){.id=owned_id, .vector=owned, .next=c->buckets[b]};
    c->buckets[b] = ++c->count;
    db->payload += bytes;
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
    free(c->records[i].id);
    free(c->records[i].vector);
    memmove(c->records + i, c->records + i + 1, (c->count - i - 1) * sizeof(record));
    --c->count;
    memset(c->buckets, 0, BUCKETS * sizeof(*c->buckets));
    for (size_t j = 0; j < c->count; ++j) {
        size_t b = bucket(c->records[j].id);
        c->records[j].next = c->buckets[b];
        c->buckets[b] = j + 1;
    }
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
// @spec CORE-006, CORE-009, CORE-010, CORE-011, CORE-016, CORE-025, CORE-026, CORE-027, CORE-028, CORE-029, CORE-030, CORE-031, CORE-039, CORE-040
mt_status mt_search(mt_db *db, const char *name, const float *q, size_t n, int k, mt_results *out) {
    collection *c;
    mt_status s = named(db, name, &c);
    if (s != MT_OK) return s;
    if ((s = vector_status(c, q, n)) != MT_OK) return s;
    if (k < 0 || k > 1000 || !out) return MT_INVALID_K;
    if (!k || !c->count) { *out = (mt_results){0}; return MT_OK; }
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
    *out = (mt_results){.hits=hits, .count=(size_t)k < c->count ? (size_t)k : c->count};
    /* Results retain the full sorted array so callers free every ID. */
    for (size_t j = out->count; j < c->count; ++j) free(hits[j].id);
    return MT_OK;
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
