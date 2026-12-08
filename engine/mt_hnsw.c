/* HNSW approximate index (included by miltoast.c).
 *
 * The design follows the public description of the Redis vector-sets module:
 * a layered proximity graph, a level drawn from the record ID, neighbor
 * selection with the diversity heuristic, and deletes that relink the
 * neighbors of the removed node (no tombstones). No Redis code is copied.
 *
 * Node data is indexed by record slot. With MT_FEATURE_PARTITION, each record
 * belongs to one of P disjoint graphs, chosen by its ID hash; links stay inside
 * one graph, and a search runs each graph and merges the results.
 * Final results are rescored with the binary64 reference distance, so every
 * reported distance is exact; only recall is approximate.
 */

#define MT_HNSW_MAX_LEVEL 15
#define MT_HNSW_MAX_M 64

struct hpair_s { double d; uint32_t slot; };
typedef struct hpair_s hpair;
typedef hscratch_t hscratch; /* cand: min-heap, res: max-heap */

static uint64_t id_hash(const char *id) {
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)id; *p; ++p) h = (h ^ *p) * 1099511628211ULL;
    return h;
}
static uint64_t mix64(uint64_t z) {
    z += 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
static int hnsw_level(const collection *c, const char *id) {
    double u = ((double)(mix64(id_hash(id)) >> 11) + 1) * 0x1p-53;
    int level = (int)floor(-log(u) / log((double)c->opts.hnsw_m));
    return level > MT_HNSW_MAX_LEVEL ? MT_HNSW_MAX_LEVEL : level;
}
static unsigned hnsw_graph_of(const collection *c, const char *id) {
    unsigned p = partition_count(c);
    return p > 1 ? (unsigned)(id_hash(id) % p) : 0;
}
static size_t mmax(const collection *c, int level) { return level ? c->opts.hnsw_m : 2 * (size_t)c->opts.hnsw_m; }
static size_t links_words(const collection *c, int level) {
    return 1 + 2 * (size_t)c->opts.hnsw_m + (size_t)level * (1 + c->opts.hnsw_m);
}
static uint32_t *hl(const collection *c, size_t slot, int level) {
    uint32_t *p = c->nodes[slot].links;
    return level == 0 ? p : p + 1 + 2 * c->opts.hnsw_m + (size_t)(level - 1) * (1 + c->opts.hnsw_m);
}

/* Graph distance from the query context to a stored record. */
static double gdist(const mt_qctx *x, size_t slot) {
    const collection *c = x->c;
    const aux_t *v = &c->aux[slot];
    size_t n = c->dimension;
    if (c->opts.features & MT_FEATURE_INT8) {
        double d = (double)v->scale * x->kern->dot_i8(x->q, row_i8(c, slot), n);
        if (c->metric == MT_L2) return x->qn2 + v->norm2 - 2 * d;
        if (c->metric == MT_IP) return -d;
        return 1 - d / (x->qn * v->norm);
    }
    if (c->metric == MT_L2) return x->kern->l2(x->q, c->records[slot].vector, n);
    double d = x->kern->dot(x->q, c->records[slot].vector, n);
    if (c->metric == MT_IP) return -d;
    return 1 - d / (x->qn * v->norm);
}
static void gdist4(const mt_qctx *x, const uint32_t *slots, double out[4]) {
    const collection *c = x->c;
    size_t n = c->dimension;
    float r[4];
    if (c->opts.features & MT_FEATURE_INT8) {
        const int8_t *v[4] = {row_i8(c, slots[0]), row_i8(c, slots[1]), row_i8(c, slots[2]), row_i8(c, slots[3])};
        x->kern->dot4_i8(x->q, v, n, r);
        for (int j = 0; j < 4; ++j) {
            const aux_t *a = &c->aux[slots[j]];
            double d = (double)a->scale * r[j];
            out[j] = c->metric == MT_L2 ? x->qn2 + a->norm2 - 2 * d : c->metric == MT_IP ? -d : 1 - d / (x->qn * a->norm);
        }
        return;
    }
    const float *v[4] = {c->records[slots[0]].vector, c->records[slots[1]].vector, c->records[slots[2]].vector, c->records[slots[3]].vector};
    if (c->metric == MT_L2) { x->kern->l24(x->q, v, n, r); for (int j = 0; j < 4; ++j) out[j] = r[j]; return; }
    x->kern->dot4(x->q, v, n, r);
    for (int j = 0; j < 4; ++j) out[j] = c->metric == MT_IP ? -(double)r[j] : 1 - r[j] / (x->qn * c->aux[slots[j]].norm);
}
/* Distance between two stored records, for neighbor selection. */
static double ndist(const collection *c, const mt_kernels *k, size_t a, size_t b) {
    const float *va = c->records[a].vector, *vb = c->records[b].vector;
    if (c->metric == MT_L2) return k->l2(va, vb, c->dimension);
    double d = k->dot(va, vb, c->dimension);
    if (c->metric == MT_IP) return -d;
    return 1 - d / (c->aux[a].norm * c->aux[b].norm);
}

static void hs_free(hscratch *s) { free(s->visited); free(s->cand); free(s->res); *s = (hscratch){0}; }
static int hs_reserve_visited(hscratch *s, size_t count) {
    size_t words = (count + 63) / 64 + 1;
    if (words > s->vwords) {
        uint64_t *v = realloc(s->visited, words * sizeof(*v));
        if (!v) return 0;
        s->visited = v;
        s->vwords = words;
    }
    memset(s->visited, 0, words * sizeof(*s->visited));
    return 1;
}
static int hp_grow(hpair **a, size_t *cap, size_t need) {
    if (need <= *cap) return 1;
    size_t c = *cap ? *cap : 64;
    while (c < need) c *= 2;
    hpair *g = realloc(*a, c * sizeof(*g));
    if (!g) return 0;
    *a = g;
    *cap = c;
    return 1;
}
static int hp_less(hpair a, hpair b) { return a.d < b.d || (a.d == b.d && a.slot < b.slot); }
static void minheap_push(hpair *h, size_t *n, hpair v) {
    size_t i = (*n)++;
    h[i] = v;
    while (i && hp_less(h[i], h[(i - 1) / 2])) { hpair t = h[i]; h[i] = h[(i - 1) / 2]; h[(i - 1) / 2] = t; i = (i - 1) / 2; }
}
static hpair minheap_pop(hpair *h, size_t *n) {
    hpair top = h[0];
    h[0] = h[--*n];
    size_t i = 0;
    for (;;) {
        size_t l = 2 * i + 1, r = l + 1, m = i;
        if (l < *n && hp_less(h[l], h[m])) m = l;
        if (r < *n && hp_less(h[r], h[m])) m = r;
        if (m == i) break;
        hpair t = h[i]; h[i] = h[m]; h[m] = t; i = m;
    }
    return top;
}
static void maxheap_push(hpair *h, size_t *n, hpair v) {
    size_t i = (*n)++;
    h[i] = v;
    while (i && hp_less(h[(i - 1) / 2], h[i])) { hpair t = h[i]; h[i] = h[(i - 1) / 2]; h[(i - 1) / 2] = t; i = (i - 1) / 2; }
}
static void maxheap_pop(hpair *h, size_t *n) {
    h[0] = h[--*n];
    size_t i = 0;
    for (;;) {
        size_t l = 2 * i + 1, r = l + 1, m = i;
        if (l < *n && hp_less(h[m], h[l])) m = l;
        if (r < *n && hp_less(h[m], h[r])) m = r;
        if (m == i) break;
        hpair t = h[i]; h[i] = h[m]; h[m] = t; i = m;
    }
}
static int visit(hscratch *s, uint32_t slot) {
    uint64_t bit = 1ULL << (slot & 63);
    if (s->visited[slot >> 6] & bit) return 0;
    s->visited[slot >> 6] |= bit;
    return 1;
}

/* Beam search on one level. Entry points are in s->res on input; the ef best
 * nodes are in s->res (a max-heap) on output. Returns 0 on allocation failure.
 * The node `skip` (or UINT32_MAX) is never returned. */
static int search_layer(const mt_qctx *x, hscratch *s, int level, size_t ef, uint32_t skip) {
    const collection *c = x->c;
    s->ncand = 0;
    if (!hp_grow(&s->cand, &s->ccap, s->nres + 1)) return 0;
    for (size_t i = 0; i < s->nres; ++i) minheap_push(s->cand, &s->ncand, s->res[i]);
    int batch = (c->opts.features & MT_FEATURE_BATCH4) != 0;
    while (s->ncand) {
        hpair cur = minheap_pop(s->cand, &s->ncand);
        if (s->nres >= ef && cur.d > s->res[0].d) break;
        const uint32_t *nb = hl(c, cur.slot, level);
        uint32_t fresh[2 * MT_HNSW_MAX_M];
        size_t nf = 0;
        for (uint32_t i = 1; i <= nb[0]; ++i) if (visit(s, nb[i]) && nb[i] != skip) fresh[nf++] = nb[i];
        if (!hp_grow(&s->cand, &s->ccap, s->ncand + nf + 1) || !hp_grow(&s->res, &s->rcap, s->nres + nf + 1)) return 0;
        size_t i = 0;
        double d4[4];
        for (; i < nf; ) {
            size_t m = batch && nf - i >= 4 ? 4 : 1;
            if (m == 4) gdist4(x, fresh + i, d4); else d4[0] = gdist(x, fresh[i]);
            for (size_t j = 0; j < m; ++j) {
                hpair p = {d4[j], fresh[i + j]};
                if (s->nres < ef || p.d < s->res[0].d) {
                    minheap_push(s->cand, &s->ncand, p);
                    maxheap_push(s->res, &s->nres, p);
                    if (s->nres > ef) maxheap_pop(s->res, &s->nres);
                }
            }
            i += m;
        }
    }
    return 1;
}

static int cmp_hpair(const void *a, const void *b) {
    hpair x = *(const hpair *)a, y = *(const hpair *)b;
    return hp_less(x, y) ? -1 : hp_less(y, x) ? 1 : 0;
}
/* Diversity heuristic: keep a candidate only if it is nearer to the base than
 * to every neighbor already kept. cand is sorted ascending by distance.
 *
 * Exact duplicates need a special rule. The plain heuristic keeps every
 * duplicate of the base (0 < 0 is false), so a large group of equal vectors
 * links only to itself and the search beam fills with it. If the heuristic
 * removes all duplicates but one, most duplicates get no incoming link and
 * search cannot find them. Thus the base keeps at most m / 4 of its own
 * duplicates, chosen by a hash of both IDs (salt is the hash of the base ID),
 * so that each duplicate gets incoming links from random members of the
 * group. A candidate that duplicates a kept neighbor, but not the base, adds
 * no direction and is not kept. */
static int same_vector(const collection *c, uint32_t slot, const float *v) {
    return memcmp(c->records[slot].vector, v, c->dimension * sizeof(float)) == 0;
}
static size_t select_neighbors(const collection *c, const mt_kernels *k, const hpair *cand, size_t n, size_t m,
                               uint64_t salt, const float *base, uint32_t *out) {
    size_t kept = 0, ndup = 0, dupcap = m / 4 ? m / 4 : 1;
    uint32_t dups[MT_HNSW_MAX_M];
    uint64_t keys[MT_HNSW_MAX_M];
    for (size_t i = 0; i < n; ++i) {
        if (!same_vector(c, cand[i].slot, base)) continue;
        uint64_t key = mix64(id_hash(c->records[cand[i].slot].id) ^ salt);
        size_t at = ndup < dupcap ? ndup++ : dupcap;
        if (at == dupcap && key >= keys[dupcap - 1]) continue;
        if (at == dupcap) at = dupcap - 1;
        while (at > 0 && keys[at - 1] > key) { keys[at] = keys[at - 1]; dups[at] = dups[at - 1]; --at; }
        keys[at] = key;
        dups[at] = cand[i].slot;
    }
    for (size_t i = 0; i < ndup && kept < m; ++i) out[kept++] = dups[i];
    for (size_t i = 0; i < n && kept < m; ++i) {
        const float *v = c->records[cand[i].slot].vector;
        if (same_vector(c, cand[i].slot, base)) continue;
        int good = 1;
        for (size_t j = 0; j < kept && good; ++j)
            if (ndist(c, k, cand[i].slot, out[j]) < cand[i].d || same_vector(c, out[j], v)) good = 0;
        if (good) out[kept++] = cand[i].slot;
    }
    /* Fill the rest with the nearest skipped candidates (keep connectivity),
     * but never with a duplicate of the base or of a kept neighbor. */
    for (size_t i = 0; i < n && kept < m; ++i) {
        const float *v = c->records[cand[i].slot].vector;
        int skip = same_vector(c, cand[i].slot, base);
        for (size_t j = 0; j < kept && !skip; ++j) skip = out[j] == cand[i].slot || same_vector(c, out[j], v);
        if (!skip) out[kept++] = cand[i].slot;
    }
    return kept;
}

/* Neighbor choice for a pending insert or replace, computed before any state
 * changes, so an allocation failure leaves the graph unchanged. */
typedef struct {
    int level;
    unsigned graph;
    size_t count[MT_HNSW_MAX_LEVEL + 1];
    uint32_t sel[MT_HNSW_MAX_LEVEL + 1][MT_HNSW_MAX_M];
} hplan;

static int hnsw_plan(collection *c, const float *v, const char *id, uint32_t skip, hplan *plan) {
    plan->level = hnsw_level(c, id);
    plan->graph = hnsw_graph_of(c, id);
    memset(plan->count, 0, sizeof(plan->count));
    hgraph *g = &c->graphs[plan->graph];
    int64_t ep = g->entry;
    if (ep == (int64_t)skip) {
        /* Replace of the entry node: start from the highest other node. */
        int best = -1;
        ep = -1;
        for (size_t j = 0; j < c->count; ++j)
            if (j != skip && c->nodes[j].graph == plan->graph && c->nodes[j].level > best) { best = c->nodes[j].level; ep = (int64_t)j; }
    }
    if (ep < 0) return 1;
    mt_qctx x;
    qctx_init(&x, c, v, 1);
    hscratch *s = &c->scratch;
    if (!hs_reserve_visited(s, c->count + 1) || !hp_grow(&s->res, &s->rcap, 1)) return 0;
    if (skip != UINT32_MAX) visit(s, skip);
    visit(s, (uint32_t)ep);
    s->nres = 0;
    maxheap_push(s->res, &s->nres, (hpair){gdist(&x, (size_t)ep), (uint32_t)ep});
    for (int l = c->nodes[ep].level; l >= 0; --l) {
        size_t ef = l > plan->level ? 1 : c->opts.hnsw_ef_construction;
        if (!search_layer(&x, s, l, ef, skip)) return 0;
        if (l <= plan->level) {
            hpair *sorted = malloc((s->nres ? s->nres : 1) * sizeof(*sorted));
            if (!sorted) return 0;
            memcpy(sorted, s->res, s->nres * sizeof(*sorted));
            qsort(sorted, s->nres, sizeof(*sorted), cmp_hpair);
            plan->count[l] = select_neighbors(c, x.kern, sorted, s->nres, c->opts.hnsw_m, id_hash(id), v, plan->sel[l]);
            free(sorted);
        }
        if (ef == 1 && s->nres > 1) { hpair best = s->res[0]; s->nres = 1; s->res[0] = best; }
        /* Reset the visited set for the next level, keep the entry points. */
        hs_reserve_visited(s, c->count + 1);
        if (skip != UINT32_MAX) visit(s, skip);
        for (size_t i = 0; i < s->nres; ++i) visit(s, s->res[i].slot);
    }
    return 1;
}

/* Add `from` to the link list of `to` on `level`; prune when full. */
static void hnsw_add_link(collection *c, const mt_kernels *k, uint32_t to, uint32_t from, int level) {
    uint32_t *nb = hl(c, to, level);
    size_t cap = mmax(c, level);
    for (uint32_t i = 1; i <= nb[0]; ++i) if (nb[i] == from) return;
    if (nb[0] < cap) { nb[++nb[0]] = from; return; }
    hpair cand[2 * MT_HNSW_MAX_M + 1];
    size_t n = 0;
    for (uint32_t i = 1; i <= nb[0]; ++i) cand[n++] = (hpair){ndist(c, k, to, nb[i]), nb[i]};
    cand[n++] = (hpair){ndist(c, k, to, from), from};
    qsort(cand, n, sizeof(*cand), cmp_hpair);
    uint32_t out[2 * MT_HNSW_MAX_M];
    nb[0] = (uint32_t)select_neighbors(c, k, cand, n, cap, id_hash(c->records[to].id), c->records[to].vector, out);
    memcpy(nb + 1, out, nb[0] * sizeof(*out));
}

/* Link a published node using its plan. No allocation. */
static void hnsw_link(collection *c, uint32_t slot, const hplan *plan) {
    const mt_kernels *k = kernels_for(c->opts.features);
    hgraph *g = &c->graphs[plan->graph];
    c->nodes[slot].level = (uint8_t)plan->level;
    c->nodes[slot].graph = (uint8_t)plan->graph;
    int top = plan->level < g->max_level ? plan->level : g->max_level;
    for (int l = 0; l <= plan->level; ++l) hl(c, slot, l)[0] = 0;
    if (g->entry >= 0) {
        for (int l = 0; l <= top; ++l) {
            uint32_t *nb = hl(c, slot, l);
            for (size_t i = 0; i < plan->count[l]; ++i) {
                if (plan->sel[l][i] == slot) continue;
                nb[++nb[0]] = plan->sel[l][i];
                hnsw_add_link(c, k, plan->sel[l][i], slot, l);
            }
        }
    }
    g->size++;
    if (g->entry < 0 || plan->level > g->max_level) { g->entry = slot; g->max_level = plan->level; }
}

/* Remove every link to `slot` in its graph and relink the orphans with the
 * neighbors of the removed node (redis-style delete). No allocation. */
static void hnsw_unlink(collection *c, uint32_t slot) {
    const mt_kernels *k = kernels_for(c->opts.features);
    unsigned graph = c->nodes[slot].graph;
    int dlevel = c->nodes[slot].level;
    for (size_t j = 0; j < c->count; ++j) {
        if (j == slot || !c->nodes[j].links || c->nodes[j].graph != graph) continue;
        int top = c->nodes[j].level < dlevel ? c->nodes[j].level : dlevel;
        for (int l = 0; l <= top; ++l) {
            uint32_t *nb = hl(c, j, l);
            uint32_t pos = 0;
            for (uint32_t i = 1; i <= nb[0]; ++i) if (nb[i] == slot) pos = i;
            if (!pos) continue;
            nb[pos] = nb[nb[0]--];
            /* Candidates: remaining links plus links of the removed node. */
            hpair cand[4 * MT_HNSW_MAX_M + 2];
            size_t n = 0;
            for (uint32_t i = 1; i <= nb[0]; ++i) cand[n++] = (hpair){ndist(c, k, j, nb[i]), nb[i]};
            const uint32_t *dn = hl(c, slot, l);
            for (uint32_t i = 1; i <= dn[0]; ++i) {
                uint32_t o = dn[i];
                int dup = o == j || o == slot;
                for (size_t t = 0; t < n && !dup; ++t) dup = cand[t].slot == o;
                if (!dup) cand[n++] = (hpair){ndist(c, k, j, o), o};
            }
            qsort(cand, n, sizeof(*cand), cmp_hpair);
            uint32_t out[2 * MT_HNSW_MAX_M];
            nb[0] = (uint32_t)select_neighbors(c, k, cand, n, mmax(c, l), id_hash(c->records[j].id), c->records[j].vector, out);
            memcpy(nb + 1, out, nb[0] * sizeof(*out));
        }
    }
    hgraph *g = &c->graphs[graph];
    g->size--;
    if (g->entry == (int64_t)slot) {
        g->entry = -1;
        g->max_level = -1;
        for (size_t j = 0; j < c->count; ++j)
            if (j != slot && c->nodes[j].links && c->nodes[j].graph == graph && c->nodes[j].level > g->max_level) {
                g->entry = (int64_t)j;
                g->max_level = c->nodes[j].level;
            }
    }
    for (int l = 0; l <= dlevel; ++l) hl(c, slot, l)[0] = 0;
}

/* Rename slot `from` to `to` in every link list and entry point. */
static void hnsw_rename(collection *c, uint32_t from, uint32_t to) {
    unsigned graph = c->nodes[from].graph;
    for (size_t j = 0; j < c->count; ++j) {
        if (!c->nodes[j].links || c->nodes[j].graph != graph) continue;
        for (int l = 0; l <= c->nodes[j].level; ++l) {
            uint32_t *nb = hl(c, j, l);
            for (uint32_t i = 1; i <= nb[0]; ++i) if (nb[i] == from) nb[i] = to;
        }
    }
    hgraph *g = &c->graphs[graph];
    if (g->entry == (int64_t)from) g->entry = to;
}

typedef struct { const mt_qctx *x; unsigned graph; size_t ef; hscratch s; mt_status status; } hjob;
static void *hnsw_worker(void *arg) {
    hjob *j = arg;
    const collection *c = j->x->c;
    const hgraph *g = &c->graphs[j->graph];
    j->s.nres = 0;
    if (g->entry < 0) return NULL;
    if (!hs_reserve_visited(&j->s, c->count + 1) || !hp_grow(&j->s.res, &j->s.rcap, 1)) { j->status = MT_OUT_OF_MEMORY; return NULL; }
    visit(&j->s, (uint32_t)g->entry);
    maxheap_push(j->s.res, &j->s.nres, (hpair){gdist(j->x, (size_t)g->entry), (uint32_t)g->entry});
    for (int l = g->max_level; l >= 0; --l) {
        size_t ef = l ? 1 : j->ef;
        if (!search_layer(j->x, &j->s, l, ef, UINT32_MAX)) { j->status = MT_OUT_OF_MEMORY; return NULL; }
        if (l && j->s.nres > 1) { hpair best = j->s.res[0]; j->s.nres = 1; j->s.res[0] = best; }
    }
    return NULL;
}

static mt_status hnsw_search(const collection *c, const float *q, size_t k, mt_results *out) {
    mt_qctx x;
    qctx_init(&x, c, q, k);
    unsigned np = partition_count(c);
    hjob jobs[64];
    size_t ef = c->opts.hnsw_ef_search > k ? c->opts.hnsw_ef_search : k;
    /* Linear scan below the beam width (meilisearch rule): exact and cheaper. */
    if (c->count <= ef * np) return flat_search(c, q, k, out);
    for (unsigned i = 0; i < np; ++i) jobs[i] = (hjob){.x=&x, .graph=i, .ef=ef, .status=MT_OK};
    run_jobs(hnsw_worker, jobs, sizeof(jobs[0]), np, c->count >= MT_PARALLEL_MIN);
    mt_status st = MT_OK;
    size_t total = 0, n = 0;
    for (unsigned i = 0; i < np; ++i) { if (jobs[i].status != MT_OK) st = jobs[i].status; total += jobs[i].s.nres; }
    uint32_t *slots = st == MT_OK ? calloc(total ? total : 1, sizeof(*slots)) : NULL;
    if (st == MT_OK && !slots) st = MT_OUT_OF_MEMORY;
    if (st == MT_OK)
        for (unsigned i = 0; i < np; ++i)
            for (size_t j = 0; j < jobs[i].s.nres; ++j) slots[n++] = jobs[i].s.res[j].slot;
    for (unsigned i = 0; i < np; ++i) hs_free(&jobs[i].s);
    if (st != MT_OK) { free(slots); return st; }
    /* A graph that cannot reach k nodes (for example after many deletes)
     * falls back to the exact scan, so the result always has min(k, count). */
    if (n < (k < c->count ? k : c->count)) { free(slots); return flat_search(c, q, k, out); }
    st = rescore(c, q, slots, n, k, out);
    free(slots);
    return st;
}
