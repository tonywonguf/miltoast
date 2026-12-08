/* Benchmark of every valid combination of the search feature switches.
 *
 * Usage:
 *   bench_combos --name NAME --base BASE.fvecs --query QUERY.fvecs
 *                [--n N] [--q Q] [--reps R] [--metric l2|cosine|ip]
 *                [--text BASE.txt --qtext QUERY.txt [--qrels QRELS.tsv] [--ratio 0.5]]
 *                [--combos all|LIST]   LIST is comma-separated hex masks
 *
 * The parent loads the data and computes the ground truth with the reference
 * collection (no switches, the search path of the old core). Each run (one
 * combination, one repeat) is a child process, so that each run starts with a
 * clean heap and gets its own peak RSS. The order of the combinations is
 * shuffled in each repeat, so that slow drift of the machine does not favor
 * one combination. Output is one CSV line per run on stdout.
 *
 * Metrics per run: build time, heap bytes of the collection (mallinfo2),
 * peak RSS, recall@10 against the ground truth (a hit counts when its distance
 * is not larger than the 10th true distance, so that ties do not count as
 * misses), p50 and p99 latency of one query, queries per second of one client
 * thread, and nDCG@10 against relevance judgments when they are given.
 */
#define _GNU_SOURCE
#include "miltoast.h"
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define K 10

static const char *name = "set", *base_path, *query_path, *text_path, *qtext_path, *qrels_path, *combos_arg = "all";
static size_t n_max = 0, q_max = 0, reps = 5, dim;
static double ratio = 0.5;
static mt_metric metric = MT_L2;
static float *base, *queries;
static size_t nbase, nq;
static char **texts, **qtexts;
static double *truth_kth;      /* 10th true distance per query */
static int *qrels;             /* nq x nbase relevance, only with --qrels */

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static void die(const char *m) { fprintf(stderr, "bench_combos: %s\n", m); exit(2); }

static float *read_fvecs(const char *path, size_t max, size_t *count, size_t *d) {
    FILE *f = fopen(path, "rb");
    if (!f) die(path);
    float *v = NULL;
    size_t n = 0, cap = 0;
    int32_t dd;
    while ((!max || n < max) && fread(&dd, 4, 1, f) == 1) {
        if (dd <= 0 || dd > 65536 || (*d && (size_t)dd != *d)) die("bad fvecs dimension");
        *d = (size_t)dd;
        if (n == cap) { cap = cap ? cap * 2 : 1024; v = realloc(v, cap * *d * sizeof(float)); if (!v) die("memory"); }
        if (fread(v + n * *d, sizeof(float), *d, f) != *d) die("truncated fvecs");
        ++n;
    }
    fclose(f);
    *count = n;
    return v;
}
static char **read_lines(const char *path, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) die(path);
    char **l = calloc(n, sizeof(*l));
    char *line = NULL;
    size_t cap = 0;
    for (size_t i = 0; i < n; ++i) {
        ssize_t len = getline(&line, &cap, f);
        if (len < 0) die("too few text lines");
        if (len && line[len - 1] == '\n') line[--len] = 0;
        l[i] = strdup(line);
    }
    free(line);
    fclose(f);
    return l;
}

static void id_of(size_t i, char *buf) { snprintf(buf, 24, "d%zu", i); }
static int hybrid(void) { return texts != NULL; }

static mt_status build(mt_db *db, unsigned features) {
    mt_options o = mt_reference_options();
    o.features = features;
    mt_status s = mt_create_ex(db, "c", dim, metric, &o);
    char id[16];
    for (size_t i = 0; s == MT_OK && i < nbase; ++i) {
        id_of(i, id);
        s = mt_insert(db, "c", id, base + i * dim, dim);
        if (s == MT_OK && hybrid()) s = mt_set_text(db, "c", id, texts[i]);
    }
    return s;
}
static mt_status query(mt_db *db, size_t i, mt_results *r) {
    if (hybrid()) return mt_search_hybrid(db, "c", queries + i * dim, dim, qtexts[i], ratio, K, r);
    return mt_search(db, "c", queries + i * dim, dim, K, r);
}

static int cmp_double(const void *a, const void *b) {
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

typedef struct { double build_s, heap, recall, p50, p99, qps, ndcg; int status; } run_result;

static run_result run(unsigned features) {
    run_result r = {0};
    struct mallinfo2 m0 = mallinfo2();
    mt_db *db = mt_new();
    double t0 = now();
    mt_status s = build(db, features);
    r.build_s = now() - t0;
    struct mallinfo2 m1 = mallinfo2();
    r.heap = (double)(m1.uordblks + m1.hblkhd) - (double)(m0.uordblks + m0.hblkhd);
    if (s != MT_OK) { r.status = (int)s; return r; }
    mt_results res = {0};
    for (size_t i = 0; i < 20 && i < nq; ++i) { query(db, i, &res); mt_results_free(&res); } /* warm up */
    double *lat = malloc(nq * sizeof(double)), hits = 0, ndcg = 0;
    double t1 = now();
    for (size_t i = 0; i < nq; ++i) {
        double a = now();
        s = query(db, i, &res);
        lat[i] = now() - a;
        if (s != MT_OK) { r.status = (int)s; return r; }
        for (size_t j = 0; j < res.count; ++j) hits += res.hits[j].distance <= truth_kth[i];
        if (qrels) {
            double dcg = 0, idcg = 0;
            for (size_t j = 0; j < res.count; ++j) {
                size_t di = strtoul(res.hits[j].id + 1, NULL, 10);
                int rel = qrels[i * nbase + di];
                dcg += (pow(2, rel) - 1) / log2((double)j + 2);
            }
            /* Ideal order: the judged documents, largest relevance first. */
            int rels[K] = {0};
            for (size_t d = 0; d < nbase; ++d) {
                int v = qrels[i * nbase + d];
                for (int t = 0; t < K; ++t) if (v > rels[t]) { memmove(rels + t + 1, rels + t, (K - t - 1) * sizeof(int)); rels[t] = v; break; }
            }
            for (int t = 0; t < K; ++t) idcg += (pow(2, rels[t]) - 1) / log2(t + 2.0);
            ndcg += idcg > 0 ? dcg / idcg : 0;
        }
        mt_results_free(&res);
    }
    double total = now() - t1;
    qsort(lat, nq, sizeof(double), cmp_double);
    r.p50 = lat[nq / 2] * 1e6;
    r.p99 = lat[(size_t)ceil(0.99 * (double)nq) - 1] * 1e6;
    r.qps = (double)nq / total;
    r.recall = hits / (double)(nq * K);
    r.ndcg = qrels ? ndcg / (double)nq : NAN;
    free(lat);
    mt_free(db);
    return r;
}

static void ground_truth(void) {
    mt_db *db = mt_new();
    unsigned f = hybrid() ? MT_FEATURE_HYBRID : 0; /* exact vector search, plus BM25 for hybrid */
    double t0 = now();
    if (build(db, f) != MT_OK) die("reference build failed");
    truth_kth = malloc(nq * sizeof(double));
    for (size_t i = 0; i < nq; ++i) {
        mt_results r = {0};
        if (query(db, i, &r) != MT_OK || !r.count) die("reference search failed");
        truth_kth[i] = r.hits[r.count - 1].distance;
        mt_results_free(&r);
    }
    fprintf(stderr, "%s: ground truth for %zu queries in %.1f s\n", name, nq, now() - t0);
    mt_free(db);
}

static int valid(unsigned f) {
    if ((f & MT_FEATURE_HNSW) && (f & MT_FEATURE_BLOCKED)) return 0;
    return !hybrid() || (f & MT_FEATURE_HYBRID); /* a hybrid query needs the text index */
}

int main(int argc, char **argv) {
    for (int i = 1; i + 1 < argc; i += 2) {
        const char *a = argv[i], *v = argv[i + 1];
        if (!strcmp(a, "--name")) name = v;
        else if (!strcmp(a, "--base")) base_path = v;
        else if (!strcmp(a, "--query")) query_path = v;
        else if (!strcmp(a, "--text")) text_path = v;
        else if (!strcmp(a, "--qtext")) qtext_path = v;
        else if (!strcmp(a, "--qrels")) qrels_path = v;
        else if (!strcmp(a, "--n")) n_max = strtoul(v, NULL, 10);
        else if (!strcmp(a, "--q")) q_max = strtoul(v, NULL, 10);
        else if (!strcmp(a, "--reps")) reps = strtoul(v, NULL, 10);
        else if (!strcmp(a, "--ratio")) ratio = atof(v);
        else if (!strcmp(a, "--combos")) combos_arg = v;
        else if (!strcmp(a, "--metric")) metric = !strcmp(v, "cosine") ? MT_COSINE : !strcmp(v, "ip") ? MT_IP : MT_L2;
        else die("unknown argument");
    }
    if (!base_path || !query_path) die("--base and --query are required");
    base = read_fvecs(base_path, n_max, &nbase, &dim);
    queries = read_fvecs(query_path, q_max, &nq, &dim);
    if (text_path && qtext_path) { texts = read_lines(text_path, nbase); qtexts = read_lines(qtext_path, nq); }
    if (qrels_path) {
        qrels = calloc(nq * nbase, sizeof(int));
        FILE *f = fopen(qrels_path, "r");
        if (!f) die(qrels_path);
        size_t qi, di;
        int rel;
        while (fscanf(f, "%zu %zu %d", &qi, &di, &rel) == 3) if (qi < nq && di < nbase) qrels[qi * nbase + di] = rel;
        fclose(f);
    }
    fprintf(stderr, "%s: %zu records, %zu queries, dimension %zu, kernel %s\n", name, nbase, nq, dim, mt_kernel_name());
    ground_truth();

    unsigned combos[128];
    size_t nc = 0;
    if (!strcmp(combos_arg, "all")) {
        for (unsigned f = 0; f <= MT_FEATURE_ALL; ++f) if (valid(f)) combos[nc++] = f;
    } else {
        for (const char *p = combos_arg; *p && nc < 128;) {
            char *end;
            combos[nc++] = (unsigned)strtoul(p, &end, 16);
            p = *end == ',' ? end + 1 : end;
        }
    }
    printf("set,features,rep,status,build_s,heap_bytes,maxrss_kb,recall10,p50_us,p99_us,qps,ndcg10\n");
    fflush(stdout);
    uint64_t seed = 12345;
    for (size_t rep = 0; rep < reps; ++rep) {
        for (size_t i = nc; i > 1; --i) { /* Fisher-Yates shuffle per repeat */
            seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
            size_t j = (size_t)(seed >> 33) % i;
            unsigned t = combos[i - 1]; combos[i - 1] = combos[j]; combos[j] = t;
        }
        for (size_t c = 0; c < nc; ++c) {
            int fd[2];
            if (pipe(fd)) die("pipe");
            pid_t pid = fork();
            if (pid < 0) die("fork");
            if (!pid) {
                close(fd[0]);
                run_result r = run(combos[c]);
                if (write(fd[1], &r, sizeof(r)) != (ssize_t)sizeof(r)) _exit(3);
                _exit(0);
            }
            close(fd[1]);
            run_result r = {.status = -1};
            ssize_t got = read(fd[0], &r, sizeof(r));
            close(fd[0]);
            int wstatus;
            struct rusage ru;
            wait4(pid, &wstatus, 0, &ru);
            if (got != (ssize_t)sizeof(r)) r.status = -1;
            printf("%s,%02x,%zu,%d,%.4f,%.0f,%ld,%.5f,%.1f,%.1f,%.1f,%.5f\n", name, combos[c], rep, r.status, r.build_s, r.heap,
                   ru.ru_maxrss, r.recall, r.p50, r.p99, r.qps, r.ndcg);
            fflush(stdout);
            fprintf(stderr, "%s rep %zu combo %02x: recall %.4f qps %.0f build %.1f s\n", name, rep, combos[c], r.recall, r.qps, r.build_s);
        }
    }
    return 0;
}
