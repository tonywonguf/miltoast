/* Keyword index and hybrid ratio merge (included by miltoast.c).
 *
 * The merge follows the public description of meilisearch hybrid search:
 * run keyword search and vector search separately, weight each score by the
 * semantic ratio, and do one ordered merge by score. A record that is in both
 * lists is kept once, with its higher weighted score. No meilisearch code is
 * copied. Keyword scores are BM25 (k1 = 1.2, b = 0.75), divided by the best
 * score of the query so that they are in [0, 1].
 */

#define MT_TEXT_MAX 65535
#define MT_TOKEN_MAX 64

typedef struct { uint32_t slot, tf; } posting;
typedef struct { char *text; uint32_t df; posting *post; uint32_t npost, cap; } term_entry;
typedef struct { uint32_t term, tf; } doc_term;
typedef struct { doc_term *terms; uint32_t nterms, len; } text_doc;
struct text_index {
    term_entry *terms; size_t nterms, cap;
    uint32_t *table; size_t tcap; /* open addressing, term index + 1 */
    text_doc *docs;               /* per slot, sized to collection capacity */
    size_t ndocs;                 /* records with at least one token */
    uint64_t total_len;
};

static int valid_doc_text(const char *t) {
    if (!t) return 0;
    size_t n = 0;
    for (; t[n]; ++n) if (n >= MT_TEXT_MAX || (unsigned char)t[n] < 0x20 || (unsigned char)t[n] > 0x7e) return 0;
    return 1;
}
static uint64_t term_hash(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; ++i) h = (h ^ (unsigned char)s[i]) * 1099511628211ULL;
    return h;
}
static int64_t term_find(const text_index *x, const char *s, size_t n) {
    if (!x->tcap) return -1;
    for (size_t i = term_hash(s, n) & (x->tcap - 1);; i = (i + 1) & (x->tcap - 1)) {
        uint32_t v = x->table[i];
        if (!v) return -1;
        const char *t = x->terms[v - 1].text;
        if (strlen(t) == n && memcmp(t, s, n) == 0) return v - 1;
    }
}
static int term_table_grow(text_index *x) {
    size_t cap = x->tcap ? x->tcap * 2 : 1024;
    uint32_t *t = calloc(cap, sizeof(*t));
    if (!t) return 0;
    for (size_t j = 0; j < x->nterms; ++j) {
        const char *s = x->terms[j].text;
        size_t i = term_hash(s, strlen(s)) & (cap - 1);
        while (t[i]) i = (i + 1) & (cap - 1);
        t[i] = (uint32_t)j + 1;
    }
    free(x->table);
    x->table = t;
    x->tcap = cap;
    return 1;
}
/* Find or add a term. A new term has df 0, so it is invisible to search. */
static int64_t term_intern(text_index *x, const char *s, size_t n) {
    int64_t f = term_find(x, s, n);
    if (f >= 0) return f;
    if ((x->nterms + 1) * 2 > x->tcap && !term_table_grow(x)) return -1;
    if (x->nterms == x->cap) {
        size_t cap = x->cap ? x->cap * 2 : 256;
        term_entry *g = realloc(x->terms, cap * sizeof(*g));
        if (!g) return -1;
        x->terms = g;
        x->cap = cap;
    }
    char *copy = malloc(n + 1);
    if (!copy) return -1;
    memcpy(copy, s, n);
    copy[n] = 0;
    x->terms[x->nterms] = (term_entry){.text=copy};
    size_t i = term_hash(s, n) & (x->tcap - 1);
    while (x->table[i]) i = (i + 1) & (x->tcap - 1);
    x->table[i] = (uint32_t)x->nterms + 1;
    return (int64_t)x->nterms++;
}

/* Tokens: maximal runs of ASCII letters and digits, lowercased, cut at 64. */
typedef struct { char buf[MT_TOKEN_MAX]; size_t len; const char *next; } tokenizer;
static int next_token(tokenizer *t) {
    const char *p = t->next;
    while (*p && !isalnum((unsigned char)*p)) ++p;
    if (!*p) return 0;
    t->len = 0;
    for (; *p && isalnum((unsigned char)*p); ++p)
        if (t->len < MT_TOKEN_MAX) t->buf[t->len++] = (char)tolower((unsigned char)*p);
    t->next = p;
    return 1;
}

static void text_free(text_index *x, size_t cap) {
    if (!x) return;
    for (size_t i = 0; x->docs && i < cap; ++i) free(x->docs[i].terms);
    for (size_t i = 0; i < x->nterms; ++i) { free(x->terms[i].text); free(x->terms[i].post); }
    free(x->terms);
    free(x->table);
    free(x->docs);
    free(x);
}
static int text_reserve(text_index *x, size_t old_cap, size_t cap) {
    text_doc *d = realloc(x->docs, cap * sizeof(*d));
    if (!d) return 0;
    memset(d + old_cap, 0, (cap - old_cap) * sizeof(*d));
    x->docs = d;
    return 1;
}
static void posting_remove(term_entry *t, uint32_t slot) {
    for (uint32_t i = 0; i < t->npost; ++i)
        if (t->post[i].slot == slot) { t->post[i] = t->post[--t->npost]; t->df--; return; }
}
static void doc_clear(text_index *x, uint32_t slot) {
    text_doc *d = &x->docs[slot];
    for (uint32_t i = 0; i < d->nterms; ++i) posting_remove(&x->terms[d->terms[i].term], slot);
    if (d->len) { x->ndocs--; x->total_len -= d->len; }
    free(d->terms);
    *d = (text_doc){0};
}
/* Rename a slot after a swap-remove delete. */
static void doc_rename(text_index *x, uint32_t from, uint32_t to) {
    text_doc *d = &x->docs[from];
    for (uint32_t i = 0; i < d->nterms; ++i) {
        term_entry *t = &x->terms[d->terms[i].term];
        for (uint32_t j = 0; j < t->npost; ++j) if (t->post[j].slot == from) t->post[j].slot = to;
    }
    x->docs[to] = *d;
    *d = (text_doc){0};
}
static int cmp_doc_term(const void *a, const void *b) {
    uint32_t x = ((const doc_term *)a)->term, y = ((const doc_term *)b)->term;
    return x < y ? -1 : x > y;
}

/* Set the text of one record. All allocation happens before the old text is
 * removed, so a failure leaves the index unchanged. */
static mt_status text_set(text_index *x, uint32_t slot, const char *text) {
    size_t max = strlen(text) / 2 + 1;
    doc_term *terms = malloc(max * sizeof(*terms));
    if (!terms) return MT_OUT_OF_MEMORY;
    tokenizer t = {.next=text};
    uint32_t n = 0, len = 0;
    while (next_token(&t)) {
        int64_t id = term_intern(x, t.buf, t.len);
        if (id < 0) { free(terms); return MT_OUT_OF_MEMORY; }
        terms[n++] = (doc_term){(uint32_t)id, 1};
        len++;
    }
    qsort(terms, n, sizeof(*terms), cmp_doc_term);
    uint32_t u = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (u && terms[u - 1].term == terms[i].term) terms[u - 1].tf++;
        else terms[u++] = terms[i];
    }
    for (uint32_t i = 0; i < u; ++i) {
        term_entry *e = &x->terms[terms[i].term];
        if (e->npost + 1 > e->cap) {
            uint32_t cap = e->cap ? e->cap * 2 : 4;
            posting *g = realloc(e->post, cap * sizeof(*g));
            if (!g) { free(terms); return MT_OUT_OF_MEMORY; }
            e->post = g;
            e->cap = cap;
        }
    }
    doc_clear(x, slot);
    for (uint32_t i = 0; i < u; ++i) {
        term_entry *e = &x->terms[terms[i].term];
        e->post[e->npost++] = (posting){slot, terms[i].tf};
        e->df++;
    }
    x->docs[slot] = (text_doc){.terms=terms, .nterms=u, .len=len};
    if (len) { x->ndocs++; x->total_len += len; }
    else { free(terms); x->docs[slot] = (text_doc){0}; }
    return MT_OK;
}

typedef struct { double score; const char *id; uint32_t slot; } kw_hit;
static int cmp_kw(const void *a, const void *b) {
    const kw_hit *x = a, *y = b;
    if (x->score > y->score) return -1;
    if (x->score < y->score) return 1;
    return strcmp(x->id, y->id);
}

/* BM25 top k. Output is sorted by score (descending), then ID. */
static mt_status text_search(const collection *c, const char *query, size_t k, kw_hit **out, size_t *count) {
    const text_index *x = c->text;
    *out = NULL;
    *count = 0;
    if (!x->ndocs || !k) return MT_OK;
    double *score = calloc(c->count ? c->count : 1, sizeof(*score));
    uint32_t *touched = malloc((c->count ? c->count : 1) * sizeof(*touched));
    if (!score || !touched) { free(score); free(touched); return MT_OUT_OF_MEMORY; }
    size_t nt = 0;
    double avg = (double)x->total_len / (double)x->ndocs, n = (double)x->ndocs;
    tokenizer t = {.next=query};
    /* Each distinct query term counts one time. */
    uint8_t *seen = calloc(x->nterms ? x->nterms : 1, 1);
    if (!seen) { free(score); free(touched); return MT_OUT_OF_MEMORY; }
    while (next_token(&t)) {
        int64_t id = term_find(x, t.buf, t.len);
        if (id < 0 || !x->terms[id].df || seen[id]) continue;
        seen[id] = 1;
        const term_entry *e = &x->terms[id];
        double idf = log(1 + (n - e->df + 0.5) / (e->df + 0.5));
        for (uint32_t i = 0; i < e->npost; ++i) {
            uint32_t s = e->post[i].slot;
            double tf = e->post[i].tf, dl = x->docs[s].len;
            if (score[s] == 0) touched[nt++] = s;
            score[s] += idf * tf * 2.2 / (tf + 1.2 * (0.25 + 0.75 * dl / avg));
        }
    }
    free(seen);
    kw_hit *hits = malloc((nt ? nt : 1) * sizeof(*hits));
    if (!hits) { free(score); free(touched); return MT_OUT_OF_MEMORY; }
    for (size_t i = 0; i < nt; ++i) hits[i] = (kw_hit){score[touched[i]], c->records[touched[i]].id, touched[i]};
    qsort(hits, nt, sizeof(*hits), cmp_kw);
    free(score);
    free(touched);
    *out = hits;
    *count = nt < k ? nt : k;
    return MT_OK;
}

static double vector_score(mt_metric m, double d) {
    if (m == MT_COSINE) return 1 - d / 2;
    if (m == MT_IP) return 1 / (1 + exp(d));
    return 1 / (1 + d);
}
