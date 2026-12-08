/* Screening kernels for the optional fast search paths.
 *
 * This file is included by miltoast.c (one translation unit). The kernels
 * compute binary32 screening values only. Every exact path rescores its
 * candidates with the binary64 reference distance, so a kernel never decides
 * a reported distance. Each kernel result must stay inside the error bound
 * gamma(n) * sum(|a[i] * b[i]|) plus an underflow term, for any summation
 * order. test_kernels.c checks every kernel against that bound.
 *
 * Switches:
 *   MT_FEATURE_SIMD   selects the best kernel table for this CPU at run time
 *                     (AVX2 and FMA), with the environment variable
 *                     MILTOAST_KERNEL=scalar|avx2 as an override.
 *   MT_FEATURE_BATCH4 scores four stored vectors in one pass over the query.
 */

#include <stdint.h>

typedef struct {
    const char *name;
    float (*dot)(const float *a, const float *b, size_t n);
    float (*l2)(const float *a, const float *b, size_t n);
    void (*dot4)(const float *q, const float *const v[4], size_t n, float out[4]);
    void (*l24)(const float *q, const float *const v[4], size_t n, float out[4]);
    float (*dot_i8)(const float *q, const int8_t *c, size_t n);
    void (*dot4_i8)(const float *q, const int8_t *const c[4], size_t n, float out[4]);
} mt_kernels;

/* Portable kernels: four independent accumulators, binary32. */
static float k_dot_scalar(const float *a, const float *b, size_t n) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        s0 += a[i] * b[i]; s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2]; s3 += a[i + 3] * b[i + 3];
    }
    for (; i < n; ++i) s0 += a[i] * b[i];
    return (s0 + s1) + (s2 + s3);
}
static float k_l2_scalar(const float *a, const float *b, size_t n) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        float d0 = a[i] - b[i], d1 = a[i + 1] - b[i + 1], d2 = a[i + 2] - b[i + 2], d3 = a[i + 3] - b[i + 3];
        s0 += d0 * d0; s1 += d1 * d1; s2 += d2 * d2; s3 += d3 * d3;
    }
    for (; i < n; ++i) { float d = a[i] - b[i]; s0 += d * d; }
    return (s0 + s1) + (s2 + s3);
}
static void k_dot4_scalar(const float *q, const float *const v[4], size_t n, float out[4]) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    const float *a = v[0], *b = v[1], *c = v[2], *d = v[3];
    for (size_t i = 0; i < n; ++i) {
        float x = q[i];
        s0 += x * a[i]; s1 += x * b[i]; s2 += x * c[i]; s3 += x * d[i];
    }
    out[0] = s0; out[1] = s1; out[2] = s2; out[3] = s3;
}
static void k_l24_scalar(const float *q, const float *const v[4], size_t n, float out[4]) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    const float *a = v[0], *b = v[1], *c = v[2], *d = v[3];
    for (size_t i = 0; i < n; ++i) {
        float x = q[i], e0 = x - a[i], e1 = x - b[i], e2 = x - c[i], e3 = x - d[i];
        s0 += e0 * e0; s1 += e1 * e1; s2 += e2 * e2; s3 += e3 * e3;
    }
    out[0] = s0; out[1] = s1; out[2] = s2; out[3] = s3;
}
static float k_dot_i8_scalar(const float *q, const int8_t *c, size_t n) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        s0 += q[i] * (float)c[i]; s1 += q[i + 1] * (float)c[i + 1];
        s2 += q[i + 2] * (float)c[i + 2]; s3 += q[i + 3] * (float)c[i + 3];
    }
    for (; i < n; ++i) s0 += q[i] * (float)c[i];
    return (s0 + s1) + (s2 + s3);
}
static void k_dot4_i8_scalar(const float *q, const int8_t *const c[4], size_t n, float out[4]) {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    for (size_t i = 0; i < n; ++i) {
        float x = q[i];
        s0 += x * (float)c[0][i]; s1 += x * (float)c[1][i];
        s2 += x * (float)c[2][i]; s3 += x * (float)c[3][i];
    }
    out[0] = s0; out[1] = s1; out[2] = s2; out[3] = s3;
}

static const mt_kernels kernels_scalar = {
    "scalar", k_dot_scalar, k_l2_scalar, k_dot4_scalar, k_l24_scalar, k_dot_i8_scalar, k_dot4_i8_scalar
};

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#define MT_HAVE_AVX2 1
#include <immintrin.h>
#define MT_AVX2 __attribute__((target("avx2,fma")))

MT_AVX2 static float hsum256(__m256 v) {
    __m128 lo = _mm256_castps256_ps128(v), hi = _mm256_extractf128_ps(v, 1);
    lo = _mm_add_ps(lo, hi);
    __m128 sh = _mm_movehdup_ps(lo);
    lo = _mm_add_ps(lo, sh);
    sh = _mm_movehl_ps(sh, lo);
    return _mm_cvtss_f32(_mm_add_ss(lo, sh));
}
/* Tail loads use a mask, so no scalar remainder loop is needed (tesseract). */
MT_AVX2 static __m256i tail_mask(size_t r) {
    static const int32_t m[16] = {-1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0};
    return _mm256_loadu_si256((const __m256i *)(m + 8 - r));
}
MT_AVX2 static float k_dot_avx2(const float *a, const float *b, size_t n) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
        s1 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8), s1);
    }
    for (; i + 8 <= n; i += 8) s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i), s0);
    if (i < n) {
        __m256i m = tail_mask(n - i);
        s1 = _mm256_fmadd_ps(_mm256_maskload_ps(a + i, m), _mm256_maskload_ps(b + i, m), s1);
    }
    return hsum256(_mm256_add_ps(s0, s1));
}
MT_AVX2 static float k_l2_avx2(const float *a, const float *b, size_t n) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        __m256 d0 = _mm256_sub_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i));
        __m256 d1 = _mm256_sub_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8));
        s0 = _mm256_fmadd_ps(d0, d0, s0);
        s1 = _mm256_fmadd_ps(d1, d1, s1);
    }
    for (; i + 8 <= n; i += 8) {
        __m256 d = _mm256_sub_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i));
        s0 = _mm256_fmadd_ps(d, d, s0);
    }
    if (i < n) {
        __m256i m = tail_mask(n - i);
        __m256 d = _mm256_sub_ps(_mm256_maskload_ps(a + i, m), _mm256_maskload_ps(b + i, m));
        s1 = _mm256_fmadd_ps(d, d, s1);
    }
    return hsum256(_mm256_add_ps(s0, s1));
}
/* Four stored vectors per pass: the query load is shared (elasticsearch). */
MT_AVX2 static void k_dot4_avx2(const float *q, const float *const v[4], size_t n, float out[4]) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps(), s2 = _mm256_setzero_ps(), s3 = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 x = _mm256_loadu_ps(q + i);
        s0 = _mm256_fmadd_ps(x, _mm256_loadu_ps(v[0] + i), s0);
        s1 = _mm256_fmadd_ps(x, _mm256_loadu_ps(v[1] + i), s1);
        s2 = _mm256_fmadd_ps(x, _mm256_loadu_ps(v[2] + i), s2);
        s3 = _mm256_fmadd_ps(x, _mm256_loadu_ps(v[3] + i), s3);
    }
    if (i < n) {
        __m256i m = tail_mask(n - i);
        __m256 x = _mm256_maskload_ps(q + i, m);
        s0 = _mm256_fmadd_ps(x, _mm256_maskload_ps(v[0] + i, m), s0);
        s1 = _mm256_fmadd_ps(x, _mm256_maskload_ps(v[1] + i, m), s1);
        s2 = _mm256_fmadd_ps(x, _mm256_maskload_ps(v[2] + i, m), s2);
        s3 = _mm256_fmadd_ps(x, _mm256_maskload_ps(v[3] + i, m), s3);
    }
    out[0] = hsum256(s0); out[1] = hsum256(s1); out[2] = hsum256(s2); out[3] = hsum256(s3);
}
MT_AVX2 static void k_l24_avx2(const float *q, const float *const v[4], size_t n, float out[4]) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps(), s2 = _mm256_setzero_ps(), s3 = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 x = _mm256_loadu_ps(q + i);
        __m256 d0 = _mm256_sub_ps(x, _mm256_loadu_ps(v[0] + i));
        __m256 d1 = _mm256_sub_ps(x, _mm256_loadu_ps(v[1] + i));
        __m256 d2 = _mm256_sub_ps(x, _mm256_loadu_ps(v[2] + i));
        __m256 d3 = _mm256_sub_ps(x, _mm256_loadu_ps(v[3] + i));
        s0 = _mm256_fmadd_ps(d0, d0, s0); s1 = _mm256_fmadd_ps(d1, d1, s1);
        s2 = _mm256_fmadd_ps(d2, d2, s2); s3 = _mm256_fmadd_ps(d3, d3, s3);
    }
    if (i < n) {
        __m256i m = tail_mask(n - i);
        __m256 x = _mm256_maskload_ps(q + i, m);
        __m256 d0 = _mm256_sub_ps(x, _mm256_maskload_ps(v[0] + i, m));
        __m256 d1 = _mm256_sub_ps(x, _mm256_maskload_ps(v[1] + i, m));
        __m256 d2 = _mm256_sub_ps(x, _mm256_maskload_ps(v[2] + i, m));
        __m256 d3 = _mm256_sub_ps(x, _mm256_maskload_ps(v[3] + i, m));
        s0 = _mm256_fmadd_ps(d0, d0, s0); s1 = _mm256_fmadd_ps(d1, d1, s1);
        s2 = _mm256_fmadd_ps(d2, d2, s2); s3 = _mm256_fmadd_ps(d3, d3, s3);
    }
    out[0] = hsum256(s0); out[1] = hsum256(s1); out[2] = hsum256(s2); out[3] = hsum256(s3);
}
/* int8 codes: widen 8 codes to binary32, then FMA with the binary32 query. */
MT_AVX2 static __m256 load_i8x8(const int8_t *c) {
    long long bits;
    memcpy(&bits, c, sizeof(bits));
    return _mm256_cvtepi32_ps(_mm256_cvtepi8_epi32(_mm_cvtsi64_si128(bits)));
}
MT_AVX2 static float k_dot_i8_avx2(const float *q, const int8_t *c, size_t n) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(q + i), load_i8x8(c + i), s0);
        s1 = _mm256_fmadd_ps(_mm256_loadu_ps(q + i + 8), load_i8x8(c + i + 8), s1);
    }
    for (; i + 8 <= n; i += 8) s0 = _mm256_fmadd_ps(_mm256_loadu_ps(q + i), load_i8x8(c + i), s0);
    float s = hsum256(_mm256_add_ps(s0, s1));
    for (; i < n; ++i) s += q[i] * (float)c[i];
    return s;
}
MT_AVX2 static void k_dot4_i8_avx2(const float *q, const int8_t *const c[4], size_t n, float out[4]) {
    __m256 s0 = _mm256_setzero_ps(), s1 = _mm256_setzero_ps(), s2 = _mm256_setzero_ps(), s3 = _mm256_setzero_ps();
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 x = _mm256_loadu_ps(q + i);
        s0 = _mm256_fmadd_ps(x, load_i8x8(c[0] + i), s0);
        s1 = _mm256_fmadd_ps(x, load_i8x8(c[1] + i), s1);
        s2 = _mm256_fmadd_ps(x, load_i8x8(c[2] + i), s2);
        s3 = _mm256_fmadd_ps(x, load_i8x8(c[3] + i), s3);
    }
    float r[4] = {hsum256(s0), hsum256(s1), hsum256(s2), hsum256(s3)};
    for (; i < n; ++i)
        for (int j = 0; j < 4; ++j) r[j] += q[i] * (float)c[j][i];
    memcpy(out, r, sizeof(r));
}
static const mt_kernels kernels_avx2 = {
    "avx2", k_dot_avx2, k_l2_avx2, k_dot4_avx2, k_l24_avx2, k_dot_i8_avx2, k_dot4_i8_avx2
};
#endif

/* Run-time dispatch: one pointer is set once, like a Go init() that swaps
 * package function variables (kitty). The override makes runs repeatable. */
static const mt_kernels *kernels_best;
static pthread_once_t kernels_once = PTHREAD_ONCE_INIT;
static void kernels_init(void) {
    kernels_best = &kernels_scalar;
#ifdef MT_HAVE_AVX2
    const char *force = getenv("MILTOAST_KERNEL");
    int avx2 = __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
    if (avx2 && !(force && strcmp(force, "scalar") == 0)) kernels_best = &kernels_avx2;
#endif
}
// @spec CORE-049
static const mt_kernels *kernels_for(unsigned features) {
    if (!(features & MT_FEATURE_SIMD)) return &kernels_scalar;
    pthread_once(&kernels_once, kernels_init);
    return kernels_best;
}
const char *mt_kernel_name(void) { return kernels_for(MT_FEATURE_SIMD)->name; }

/* Test hook: the kernel tables that this CPU can run, for test_kernels.c. */
size_t mt_kernel_tables(const void **tables, size_t max) {
    size_t n = 0;
    if (n < max) tables[n++] = &kernels_scalar;
#ifdef MT_HAVE_AVX2
    if (n < max && __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma")) tables[n++] = &kernels_avx2;
#endif
    return n;
}
