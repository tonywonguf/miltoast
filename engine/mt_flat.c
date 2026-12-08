/* Exact flat search with screening (included by miltoast.c).
 *
 * Every flat combination of features gives the same IDs and the same
 * distances as the reference search:
 *   1. A binary32 kernel computes a screening value s and an error bound e
 *      for each record, so that |s - reference distance| <= e.
 *   2. T is the k-th smallest upper bound s + e.
 *   3. Each record with lower bound s - e <= T is a candidate. The reference
 *      top k is a subset of the candidates (proof in core-design.md).
 *   4. The candidates are rescored with the binary64 reference distance and
 *      sorted by distance, then ID.
 * A non-finite s or e becomes e = infinity, so the record is always rescored.
 */

typedef struct { uint32_t slot; double lower; } mt_cand;
typedef struct {
    mt_cand *cand; size_t ncand, capcand;
    double *heap; size_t nheap; /* max-heap of upper bounds, at most k */
    mt_status status;
} mt_part;
typedef struct {
    const collection *c;
    const mt_kernels *kern;
    const float *q;
    double qn2, qn; /* squared norm and norm of the query */
    double g, a;    /* relative and absolute screening error terms */
    size_t k;
} mt_qctx;

static double gamma_n(size_t n) {
    const double u = 0x1p-24;
    double nu = (double)n * u;
    return nu / (1 - nu);
}
static void qctx_init(mt_qctx *x, const collection *c, const float *q, size_t k) {
    double n2 = 0;
    for (size_t i = 0; i < c->dimension; ++i) n2 += (double)q[i] * q[i];
    *x = (mt_qctx){.c=c, .kern=kernels_for(c->opts.features), .q=q, .qn2=n2, .qn=sqrt(n2), .k=k};
    x->g = 2 * gamma_n(c->dimension + 8);
    x->a = (double)(2 * c->dimension + 8) * 0x1p-149;
}

/* Screening value and bound for one record from a binary32 dot product. */
static void screen_dot(const mt_qctx *x, size_t slot, float dot, double *s, double *e) {
    const aux_t *v = &x->c->aux[slot];
    double err = x->g * x->qn * v->norm + x->a;
    switch (x->c->metric) {
    case MT_IP: *s = -(double)dot; *e = err; break;
    case MT_L2: *s = x->qn2 + v->norm2 - 2 * (double)dot; *e = 2 * err + 1e-15 * (x->qn2 + v->norm2); break;
    default: {
        double den = x->qn * v->norm, r = dot / den;
        if (!isfinite(r)) { *s = 0; *e = INFINITY; return; } /* the clamp must not hide an overflow */
        if (r > 1) r = 1;
        if (r < -1) r = -1;
        *s = 1 - r; *e = err / den + 1e-12;
    }
    }
    if (!isfinite(*s) || !isfinite(*e)) { *s = 0; *e = INFINITY; }
}
/* Screening value and bound from a binary32 squared-L2 kernel. */
static void screen_l2(const mt_qctx *x, float l2, double *s, double *e) {
    *s = l2;
    *e = 1.5 * x->g * *s + x->a;
    if (!isfinite(*s) || !isfinite(*e)) { *s = 0; *e = INFINITY; }
}
/* Screening value and bound from an int8 dot product: dot(q, code) * scale. */
static void screen_i8(const mt_qctx *x, size_t slot, float dot, double *s, double *e) {
    const aux_t *v = &x->c->aux[slot];
    double d = (double)v->scale * dot;
    double err = x->qn * v->qerr * (1 + 1e-9) + x->g * x->qn * v->qnorm + x->a * (127.0 * v->scale + 1);
    switch (x->c->metric) {
    case MT_IP: *s = -d; *e = err; break;
    case MT_L2: *s = x->qn2 + v->norm2 - 2 * d; *e = 2 * err + 1e-15 * (x->qn2 + v->norm2); break;
    default: {
        double den = x->qn * v->norm, r = d / den;
        if (!isfinite(r)) { *s = 0; *e = INFINITY; return; }
        if (r > 1) r = 1;
        if (r < -1) r = -1;
        *s = 1 - r; *e = err / den + 1e-12;
    }
    }
    if (!isfinite(*s) || !isfinite(*e)) { *s = 0; *e = INFINITY; }
}

static const float *row_f32(const collection *c, size_t slot) {
    return c->slab ? c->slab + slot * c->dimension : c->records[slot].vector;
}
static const int8_t *row_i8(const collection *c, size_t slot) { return c->codes + slot * c->dimension; }

/* Screen up to four records (slots[0..m)) in one call. */
static void screen4(const mt_qctx *x, const size_t *slots, size_t m, double s[4], double e[4]) {
    const collection *c = x->c;
    const mt_kernels *k = x->kern;
    size_t n = c->dimension;
    unsigned f = c->opts.features;
    float out[4];
    if (f & MT_FEATURE_INT8) {
        if ((f & MT_FEATURE_BATCH4) && m == 4) {
            const int8_t *v[4] = {row_i8(c, slots[0]), row_i8(c, slots[1]), row_i8(c, slots[2]), row_i8(c, slots[3])};
            k->dot4_i8(x->q, v, n, out);
        } else for (size_t j = 0; j < m; ++j) out[j] = k->dot_i8(x->q, row_i8(c, slots[j]), n);
        for (size_t j = 0; j < m; ++j) screen_i8(x, slots[j], out[j], &s[j], &e[j]);
        return;
    }
    /* Squared L2 uses the direct kernel, except in blocked mode, which uses
     * stored norms and a dot product (the faiss norm decomposition). */
    int direct = c->metric == MT_L2 && !(f & MT_FEATURE_BLOCKED);
    if ((f & MT_FEATURE_BATCH4) && m == 4) {
        const float *v[4] = {row_f32(c, slots[0]), row_f32(c, slots[1]), row_f32(c, slots[2]), row_f32(c, slots[3])};
        if (direct) k->l24(x->q, v, n, out); else k->dot4(x->q, v, n, out);
    } else {
        for (size_t j = 0; j < m; ++j)
            out[j] = direct ? k->l2(x->q, row_f32(c, slots[j]), n) : k->dot(x->q, row_f32(c, slots[j]), n);
    }
    for (size_t j = 0; j < m; ++j) {
        if (direct) screen_l2(x, out[j], &s[j], &e[j]);
        else screen_dot(x, slots[j], out[j], &s[j], &e[j]);
    }
}
#ifdef MT_CHECK_BOUNDS
static double distance(const collection *c, const float *q, const float *v);
/* Debug builds: assert |s - reference distance| <= e for every record. */
static void check_bounds(const mt_qctx *x, const size_t *slots, size_t m, const double *s, const double *e) {
    for (size_t j = 0; j < m; ++j) {
        double r = distance(x->c, x->q, x->c->records[slots[j]].vector);
        if (!(fabs(s[j] - r) <= e[j])) {
            fprintf(stderr, "BOUND slot %zu metric %d features %#x: s %.17g e %.17g ref %.17g\n", slots[j], x->c->metric, x->c->opts.features, s[j], e[j], r);
            abort();
        }
    }
}
#define CHECK_BOUNDS(x, slots, m, s, e) check_bounds(x, slots, m, s, e)
#else
#define CHECK_BOUNDS(x, slots, m, s, e) ((void)0)
#endif

static void heap_push_max(double *h, size_t *n, size_t k, double v) {
    if (*n < k) {
        size_t i = (*n)++;
        h[i] = v;
        while (i && h[(i - 1) / 2] < h[i]) { double t = h[i]; h[i] = h[(i - 1) / 2]; h[(i - 1) / 2] = t; i = (i - 1) / 2; }
    } else if (k && v < h[0]) {
        h[0] = v;
        size_t i = 0;
        for (;;) {
            size_t l = 2 * i + 1, r = l + 1, m = i;
            if (l < *n && h[l] > h[m]) m = l;
            if (r < *n && h[r] > h[m]) m = r;
            if (m == i) break;
            double t = h[i]; h[i] = h[m]; h[m] = t; i = m;
        }
    }
}
static double part_threshold(const mt_part *p, size_t k) { return p->nheap < k ? INFINITY : p->heap[0]; }
static int cand_push(mt_part *p, uint32_t slot, double lower) {
    if (p->ncand == p->capcand) {
        size_t cap = p->capcand ? p->capcand * 2 : 64;
        mt_cand *g = realloc(p->cand, cap * sizeof(*g));
        if (!g) return 0;
        p->cand = g;
        p->capcand = cap;
    }
    p->cand[p->ncand++] = (mt_cand){slot, lower};
    return 1;
}

/* Blocked mode: tiles of 64 records, a streaming top-k heap of upper bounds
 * and a candidate buffer filtered by the current threshold. */
static void scan_blocked(const mt_qctx *x, size_t lo, size_t hi, mt_part *p) {
    size_t slots[4];
    double s[4], e[4];
    for (size_t t = lo; t < hi; t += 64) {
        size_t end = t + 64 < hi ? t + 64 : hi;
        for (size_t i = t; i < end; i += 4) {
            size_t m = end - i < 4 ? end - i : 4;
            for (size_t j = 0; j < m; ++j) slots[j] = i + j;
            screen4(x, slots, m, s, e);
            CHECK_BOUNDS(x, slots, m, s, e);
            for (size_t j = 0; j < m; ++j) heap_push_max(p->heap, &p->nheap, x->k, s[j] + e[j]);
            double th = part_threshold(p, x->k);
            for (size_t j = 0; j < m; ++j)
                if (s[j] - e[j] <= th && !cand_push(p, (uint32_t)slots[j], s[j] - e[j])) { p->status = MT_OUT_OF_MEMORY; return; }
        }
        /* Drop candidates that the tighter threshold now excludes. */
        double th = part_threshold(p, x->k);
        if (p->ncand > 4 * x->k + 256) {
            size_t w = 0;
            for (size_t r = 0; r < p->ncand; ++r) if (p->cand[r].lower <= th) p->cand[w++] = p->cand[r];
            p->ncand = w;
        }
    }
}
/* Unblocked mode: score every record into arrays, then select. */
static void scan_full(const mt_qctx *x, size_t lo, size_t hi, mt_part *p) {
    size_t n = hi - lo;
    double *lower = malloc(n * sizeof(*lower));
    if (!lower) { p->status = MT_OUT_OF_MEMORY; return; }
    size_t slots[4];
    double s[4], e[4];
    for (size_t i = lo; i < hi; i += 4) {
        size_t m = hi - i < 4 ? hi - i : 4;
        for (size_t j = 0; j < m; ++j) slots[j] = i + j;
        screen4(x, slots, m, s, e);
        CHECK_BOUNDS(x, slots, m, s, e);
        for (size_t j = 0; j < m; ++j) {
            lower[i - lo + j] = s[j] - e[j];
            heap_push_max(p->heap, &p->nheap, x->k, s[j] + e[j]);
        }
    }
    double th = part_threshold(p, x->k);
    for (size_t i = 0; i < n; ++i)
        if (lower[i] <= th && !cand_push(p, (uint32_t)(lo + i), lower[i])) { p->status = MT_OUT_OF_MEMORY; break; }
    free(lower);
}

typedef struct { const mt_qctx *x; size_t lo, hi; mt_part *p; } flat_job;
static void *flat_worker(void *arg) {
    flat_job *j = arg;
    if (j->x->c->opts.features & MT_FEATURE_BLOCKED) scan_blocked(j->x, j->lo, j->hi, j->p);
    else scan_full(j->x, j->lo, j->hi, j->p);
    return NULL;
}

static unsigned partition_count(const collection *c) {
    if (!(c->opts.features & MT_FEATURE_PARTITION)) return 1;
    return c->opts.partitions;
}
#define MT_PARALLEL_MIN 8192

/* Run job(i) for i in [0, n): in threads when parallel, else in order.
 * A failed thread start runs that job in the calling thread. */
static void run_jobs(void *(*fn)(void *), void *jobs, size_t size, unsigned n, int parallel) {
    pthread_t threads[64];
    int started[64] = {0};
    for (unsigned i = 1; parallel && i < n; ++i)
        started[i] = pthread_create(&threads[i], NULL, fn, (char *)jobs + i * size) == 0;
    fn(jobs);
    for (unsigned i = 1; i < n; ++i) {
        if (started[i]) pthread_join(threads[i], NULL);
        else fn((char *)jobs + i * size);
    }
}

typedef struct { double distance; const char *id; uint32_t slot; } mt_scored;
static int compare_scored(const void *a, const void *b) {
    const mt_scored *x = a, *y = b;
    if (x->distance < y->distance) return -1;
    if (x->distance > y->distance) return 1;
    return strcmp(x->id, y->id);
}
static double distance(const collection *c, const float *q, const float *v);

/* Rescore slots with the reference distance, sort, and build the result. */
static mt_status rescore(const collection *c, const float *q, const uint32_t *slots, size_t n, size_t k, mt_results *out) {
    mt_scored *sc = malloc((n ? n : 1) * sizeof(*sc));
    if (!sc) return MT_OUT_OF_MEMORY;
    for (size_t i = 0; i < n; ++i) {
        double d = distance(c, q, c->records[slots[i]].vector);
        if (d == 0) d = 0; /* normalize negative zero */
        sc[i] = (mt_scored){d, c->records[slots[i]].id, slots[i]};
    }
    qsort(sc, n, sizeof(*sc), compare_scored);
    size_t count = k < n ? k : n;
    mt_hit *hits = calloc(count ? count : 1, sizeof(*hits));
    if (!hits) { free(sc); return MT_OUT_OF_MEMORY; }
    for (size_t i = 0; i < count; ++i) {
        hits[i].id = copy_text(c->records[sc[i].slot].id);
        hits[i].distance = sc[i].distance;
        if (!hits[i].id) {
            for (size_t j = 0; j < i; ++j) free(hits[j].id);
            free(hits); free(sc);
            return MT_OUT_OF_MEMORY;
        }
    }
    free(sc);
    *out = (mt_results){.hits=hits, .count=count};
    return MT_OK;
}

static mt_status flat_search(const collection *c, const float *q, size_t k, mt_results *out) {
    mt_qctx x;
    qctx_init(&x, c, q, k);
    unsigned np = partition_count(c);
    if (np > c->count) np = (unsigned)c->count;
    if (np < 1) np = 1;
    mt_part parts[64];
    flat_job jobs[64];
    double *heaps = malloc((size_t)np * k * sizeof(double));
    if (!heaps) return MT_OUT_OF_MEMORY;
    for (unsigned i = 0; i < np; ++i) {
        parts[i] = (mt_part){.heap=heaps + (size_t)i * k, .status=MT_OK};
        /* Disjoint, deterministic partitions: contiguous slot ranges. */
        jobs[i] = (flat_job){&x, c->count * i / np, c->count * (i + 1) / np, &parts[i]};
    }
    run_jobs(flat_worker, jobs, sizeof(jobs[0]), np, c->count >= MT_PARALLEL_MIN);
    /* Global threshold: k-th smallest upper bound over all partition heaps.
     * Each partition threshold is >= the global one, so every partition kept
     * a superset of the global candidates. */
    mt_status st = MT_OK;
    double *all = malloc((size_t)np * k * sizeof(double));
    size_t nall = 0, ncand = 0;
    if (!all) st = MT_OUT_OF_MEMORY;
    for (unsigned i = 0; i < np; ++i) {
        if (parts[i].status != MT_OK) st = parts[i].status;
        ncand += parts[i].ncand;
        if (all) for (size_t j = 0; j < parts[i].nheap; ++j) all[nall++] = parts[i].heap[j];
    }
    double th = INFINITY;
    if (st == MT_OK && nall >= k) {
        double *h = heaps; /* reuse as a heap of size k */
        size_t nh = 0;
        for (size_t j = 0; j < nall; ++j) heap_push_max(h, &nh, k, all[j]);
        th = h[0];
    }
    uint32_t *slots = st == MT_OK ? malloc((ncand ? ncand : 1) * sizeof(*slots)) : NULL;
    if (st == MT_OK && !slots) st = MT_OUT_OF_MEMORY;
    size_t ns = 0;
    for (unsigned i = 0; st == MT_OK && i < np; ++i)
        for (size_t j = 0; j < parts[i].ncand; ++j)
            if (parts[i].cand[j].lower <= th) slots[ns++] = parts[i].cand[j].slot;
    if (st == MT_OK) st = rescore(c, q, slots, ns, k, out);
    for (unsigned i = 0; i < np; ++i) free(parts[i].cand);
    free(slots); free(all); free(heaps);
    return st;
}
