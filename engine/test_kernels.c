/* Kernel conformance test in the style of checkasm.
 *
 * Each kernel table that this CPU can run is compared with a binary64
 * reference. The error must be in the bound gamma(n + 2) * sum|terms| plus a
 * small term for underflow. The test uses all lengths from 0 to 300, some long
 * lengths, and pointers that are not aligned. With the argument "bench", the
 * program also prints the time of each kernel.
 *
 * The test includes the core source, so that it can see the kernel tables.
 */
#include "miltoast.c"
#include <assert.h>
#include <stdio.h>
#include <time.h>

static uint64_t rng = 88172645463325252ULL;
static double unit(void) {
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
    return (double)(rng >> 11) / 9007199254740992.0;
}
static float value(int mode) {
    double u = unit() * 2 - 1;
    if (mode == 0) return (float)u;
    if (mode == 1) return (float)(u * 1e6);
    if (mode == 2) return (float)(u * 1e-6);
    return (float)ldexp(u, (int)(unit() * 60) - 30); /* wide exponent range */
}

static long failures, checks;
static double gamma_f(size_t n) { double nu = (double)n * ldexp(1, -24); return nu / (1 - nu); }
static void expect(const char *table, const char *kernel, size_t n, size_t off, double got, double ref, double mag) {
    double bound = gamma_f(n + 2) * mag + (double)(2 * n + 8) * ldexp(1, -149);
    ++checks;
    if (!(fabs(got - ref) <= bound)) {
        if (failures++ < 10)
            fprintf(stderr, "%s.%s n=%zu off=%zu: got %.9g, reference %.9g, bound %.3g\n", table, kernel, n, off, got, ref, bound);
    }
}

static void check_table(const mt_kernels *k, size_t n, size_t off, int mode) {
    enum { PAD = 8 };
    float *q = malloc((n + PAD) * sizeof(float));
    float *v[4];
    int8_t *c[4];
    for (int j = 0; j < 4; ++j) {
        v[j] = malloc((n + PAD) * sizeof(float));
        c[j] = malloc(n + PAD);
    }
    for (size_t i = 0; i < n + PAD; ++i) {
        q[i] = value(mode);
        for (int j = 0; j < 4; ++j) { v[j][i] = value(mode); c[j][i] = (int8_t)(unit() * 255 - 127); }
    }
    const float *qa = q + off, *va[4];
    const int8_t *ca[4];
    for (int j = 0; j < 4; ++j) { va[j] = v[j] + off; ca[j] = c[j] + off; }

    double dot[4] = {0}, dmag[4] = {0}, l2[4] = {0}, idot[4] = {0}, imag[4] = {0};
    for (int j = 0; j < 4; ++j)
        for (size_t i = 0; i < n; ++i) {
            double a = qa[i], b = va[j][i], d = a - b;
            dot[j] += a * b; dmag[j] += fabs(a * b); l2[j] += d * d;
            idot[j] += a * ca[j][i]; imag[j] += fabs(a * ca[j][i]);
        }
    float o4[4], l4[4], i4[4];
    k->dot4(qa, va, n, o4);
    k->l24(qa, va, n, l4);
    k->dot4_i8(qa, ca, n, i4);
    for (int j = 0; j < 4; ++j) {
        expect(k->name, "dot", n, off, k->dot(qa, va[j], n), dot[j], dmag[j]);
        expect(k->name, "l2", n, off, k->l2(qa, va[j], n), l2[j], l2[j]);
        expect(k->name, "dot_i8", n, off, k->dot_i8(qa, ca[j], n), idot[j], imag[j]);
        expect(k->name, "dot4", n, off, o4[j], dot[j], dmag[j]);
        expect(k->name, "l24", n, off, l4[j], l2[j], l2[j]);
        expect(k->name, "dot4_i8", n, off, i4[j], idot[j], imag[j]);
    }
    free(q);
    for (int j = 0; j < 4; ++j) { free(v[j]); free(c[j]); }
}

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static void bench(const mt_kernels *k, size_t n) {
    float *a = malloc(n * sizeof(float)), *b = malloc(n * 4 * sizeof(float)), out[4];
    for (size_t i = 0; i < n; ++i) a[i] = value(0);
    for (size_t i = 0; i < n * 4; ++i) b[i] = value(0);
    const float *v[4] = {b, b + n, b + 2 * n, b + 3 * n};
    volatile float sink = 0;
    long reps = (long)(2e8 / (double)n);
    double t0 = now();
    for (long r = 0; r < reps; ++r) sink += k->dot(a, v[r & 3], n);
    double t1 = now();
    for (long r = 0; r < reps / 4; ++r) { k->dot4(a, v, n, out); sink += out[0]; }
    double t2 = now();
    printf("%-6s n=%-5zu dot %.2f ns/vector, dot4 %.2f ns/vector\n", k->name, n,
           (t1 - t0) * 1e9 / (double)reps, (t2 - t1) * 1e9 / (double)(reps / 4 * 4));
    (void)sink;
    free(a);
    free(b);
}

// @spec CORE-049
int main(int argc, char **argv) {
    const void *tables[4];
    size_t nt = mt_kernel_tables(tables, 4);
    assert(nt >= 1);
    static const size_t long_lengths[] = {511, 512, 513, 1000, 1024, 2047, 4096};
    for (size_t t = 0; t < nt; ++t) {
        const mt_kernels *k = tables[t];
        for (int mode = 0; mode < 4; ++mode) {
            for (size_t n = 0; n <= 300; ++n) check_table(k, n, n % 8, mode);
            for (size_t i = 0; i < sizeof(long_lengths) / sizeof(*long_lengths); ++i)
                for (size_t off = 0; off < 8; off += 3) check_table(k, long_lengths[i], off, mode);
        }
    }
    /* The dispatch must give the scalar table when the SIMD switch is off. */
    assert(kernels_for(0) == &kernels_scalar);
    assert(kernels_for(MT_FEATURE_SIMD) == tables[nt - 1] || getenv("MILTOAST_KERNEL"));
    printf("test_kernels: %zu tables (%s), %ld checks, %ld failures\n", nt, ((const mt_kernels *)tables[nt - 1])->name, checks, failures);
    if (argc > 1 && strcmp(argv[1], "bench") == 0)
        for (size_t t = 0; t < nt; ++t)
            for (size_t n = 16; n <= 1024; n *= 4) bench(tables[t], n);
    return failures ? 1 : 0;
}
