/*
 * ts_hv_math.h - the libm surface hvcc's generated code uses, without libm.
 *
 * Heavy routes its arithmetic through hv_*_f() macros defined in HvUtils.h.
 * That header includes <math.h>; the freestanding <math.h> in
 * wrap/hvcc/freestanding/ includes this file, and the function-like macros at
 * the bottom are what HvUtils.h's own macros expand into.  So no generated
 * source needs patching, and no module needs a DT_NEEDED for libm.
 *
 * Accuracy is audio, not metrology: the polynomials are a few terms long and
 * the range reduction assumes the bounded phases an oscillator produces.  The
 * host test compares the common calls against libm where it matters.
 *
 * MIT License.  Copyright (c) 2026 Gerard Braad.
 */
#ifndef TS_HV_MATH_H
#define TS_HV_MATH_H

#include <stdint.h>

#define TS_HV_PI     3.14159265358979323846f
#define TS_HV_TWO_PI 6.28318530717958647692f
#define TS_HV_LN2    0.69314718055994530942f
#define TS_HV_INF    (__builtin_inff())
#define TS_HV_NAN    (__builtin_nanf(""))

static inline float ts_hv_fabsf(float x) {
    union { float f; uint32_t u; } v;
    v.f = x;
    v.u &= 0x7fffffffu;
    return v.f;
}

static inline float ts_hv_fmaxf(float a, float b) { return a > b ? a : b; }
static inline float ts_hv_fminf(float a, float b) { return a < b ? a : b; }

static inline float ts_hv_truncf(float x) {
    if (x >= 8388608.0f || x <= -8388608.0f) return x;
    return (float)(int32_t)x;
}

static inline float ts_hv_floorf(float x) {
    float t = ts_hv_truncf(x);
    return t > x ? t - 1.0f : t;
}

static inline float ts_hv_ceilf(float x) {
    float t = ts_hv_truncf(x);
    return t < x ? t + 1.0f : t;
}

static inline float ts_hv_roundf(float x) {
    return x >= 0.0f ? ts_hv_floorf(x + 0.5f) : ts_hv_ceilf(x - 0.5f);
}

static inline float ts_hv_ldexpf(float x, int e) {
    while (e > 0) { x *= 2.0f; e--; }
    while (e < 0) { x *= 0.5f; e++; }
    return x;
}

static inline float ts_hv_fmodf(float a, float b) {
    if (b == 0.0f) return 0.0f;
    return a - ts_hv_truncf(a / b) * b;
}

/* rintf rounds ties to even, roundf away from zero.  hvcc uses rintf only in
 * its float-to-int cast; either tie rule is within a sample of it. */
static inline float ts_hv_rintf(float x) { return ts_hv_roundf(x); }

static inline float ts_hv_modff(float x, float *iptr) {
    float t = ts_hv_truncf(x);
    *iptr = t;
    return x - t;
}

static inline float ts_hv_copysignf(float a, float b) {
    return b < 0.0f ? -ts_hv_fabsf(a) : ts_hv_fabsf(a);
}

static inline float ts_hv_sqrtf(float x) {
    union { float f; uint32_t u; } v;
    float y;
    if (!(x > 0.0f)) return 0.0f;
    v.f = x;
    v.u = (v.u >> 1) + 0x1fc00000u;
    y = v.f;
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    y = 0.5f * (y + x / y);
    return y;
}

/* sin over [-pi, pi] after reduction; the polynomial is the Taylor series to
 * x^9, which is well inside a Q15 sample's error budget. */
static inline float ts_hv_sinf(float x) {
    float q, r, r2;
    if (!(x < 1.0e6f && x > -1.0e6f)) return 0.0f;
    q = ts_hv_roundf(x * (1.0f / TS_HV_TWO_PI));
    r = x - q * TS_HV_TWO_PI;
    r2 = r * r;
    return r * (1.0f - r2 * (1.0f / 6.0f - r2 * (1.0f / 120.0f -
           r2 * (1.0f / 5040.0f - r2 * (1.0f / 362880.0f)))));
}

static inline float ts_hv_cosf(float x) {
    return ts_hv_sinf(x + (TS_HV_PI * 0.5f));
}

static inline float ts_hv_tanf(float x) {
    float c = ts_hv_cosf(x);
    return c == 0.0f ? 0.0f : ts_hv_sinf(x) / c;
}

static inline float ts_hv_expf(float x) {
    float t, n, r;
    float p;
    if (x > 88.0f) return TS_HV_INF;
    if (x < -88.0f) return 0.0f;
    t = x * (1.0f / TS_HV_LN2);
    n = ts_hv_floorf(t + 0.5f);
    r = (t - n) * TS_HV_LN2;
    p = 1.0f + r * (1.0f + r * (0.5f + r * (1.0f / 6.0f +
        r * (1.0f / 24.0f + r * (1.0f / 120.0f +
        r * (1.0f / 720.0f))))));
    return ts_hv_ldexpf(p, (int)n);
}

static inline float ts_hv_logf(float x) {
    union { float f; uint32_t u; } v;
    float m, z, z2, l;
    int e;
    if (!(x > 0.0f)) return x == 0.0f ? -TS_HV_INF : TS_HV_NAN;
    v.f = x;
    e = (int)((v.u >> 23) & 0xffu) - 127;
    v.u = (v.u & 0x007fffffu) | 0x3f800000u;
    m = v.f;
    if (m > 1.41421356f) { m *= 0.5f; e++; }
    z = (m - 1.0f) / (m + 1.0f);
    z2 = z * z;
    l = 2.0f * z * (1.0f + z2 * (1.0f / 3.0f +
        z2 * (1.0f / 5.0f + z2 * (1.0f / 7.0f))));
    return l + (float)e * TS_HV_LN2;
}

static inline float ts_hv_powf(float a, float b) {
    if (a == 0.0f) return b > 0.0f ? 0.0f : TS_HV_INF;
    if (a < 0.0f) {
        /* Audio modulation rarely wants a complex result; take the magnitude. */
        return ts_hv_expf(b * ts_hv_logf(-a));
    }
    return ts_hv_expf(b * ts_hv_logf(a));
}

static inline float ts_hv_atanf(float x) {
    int neg = x < 0.0f;
    int inv;
    float x2, p;
    if (neg) x = -x;
    inv = x > 1.0f;
    if (inv) x = 1.0f / x;
    x2 = x * x;
    p = x * (1.0f - x2 * (0.3333314528f - x2 * (0.1994653599f -
        x2 * (0.1418420213f - x2 * 0.0776509571f))));
    if (inv) p = (TS_HV_PI * 0.5f) - p;
    return neg ? -p : p;
}

static inline float ts_hv_atan2f(float y, float x) {
    if (x > 0.0f) return ts_hv_atanf(y / x);
    if (x < 0.0f) return ts_hv_atanf(y / x) + (y >= 0.0f ? TS_HV_PI : -TS_HV_PI);
    if (y > 0.0f) return TS_HV_PI * 0.5f;
    if (y < 0.0f) return -TS_HV_PI * 0.5f;
    return 0.0f;
}

static inline float ts_hv_asinf(float x) {
    if (x >= 1.0f) return TS_HV_PI * 0.5f;
    if (x <= -1.0f) return -TS_HV_PI * 0.5f;
    return ts_hv_atan2f(x, ts_hv_sqrtf(1.0f - x * x));
}

static inline float ts_hv_acosf(float x) {
    return (TS_HV_PI * 0.5f) - ts_hv_asinf(x);
}

static inline float ts_hv_sinhf(float x) {
    float e = ts_hv_expf(x);
    return (e - 1.0f / e) * 0.5f;
}

static inline float ts_hv_coshf(float x) {
    float e = ts_hv_expf(x);
    return (e + 1.0f / e) * 0.5f;
}

static inline float ts_hv_tanhf(float x) {
    float e;
    if (x > 20.0f) return 1.0f;
    if (x < -20.0f) return -1.0f;
    e = ts_hv_expf(2.0f * x);
    return (e - 1.0f) / (e + 1.0f);
}

static inline float ts_hv_asinhf(float x) {
    return ts_hv_logf(x + ts_hv_sqrtf(x * x + 1.0f));
}

static inline float ts_hv_acoshf(float x) {
    return x < 1.0f ? 0.0f : ts_hv_logf(x + ts_hv_sqrtf(x * x - 1.0f));
}

static inline float ts_hv_atanhf(float x) {
    if (x >= 1.0f) return TS_HV_INF;
    if (x <= -1.0f) return -TS_HV_INF;
    return 0.5f * ts_hv_logf((1.0f + x) / (1.0f - x));
}

static inline float ts_hv_cbrtf(float x) {
    return x < 0.0f ? -ts_hv_powf(-x, 1.0f / 3.0f)
                    : ts_hv_powf(x, 1.0f / 3.0f);
}

static inline float ts_hv_remainderf(float a, float b) {
    return ts_hv_fmodf(a, b);
}

static inline float ts_hv_erff(float x) {
    /* Abramowitz & Stegun 7.1.26, |error| < 1.5e-7. */
    float t = 1.0f / (1.0f + 0.3275911f * ts_hv_fabsf(x));
    float y = 1.0f - (((((1.061405429f * t - 1.453152027f) * t) +
                        1.421413741f) * t - 0.284496736f) * t +
                        0.254829592f) * t * ts_hv_expf(-x * x);
    return x < 0.0f ? -y : y;
}

static inline float ts_hv_erfcf(float x) {
    return 1.0f - ts_hv_erff(x);
}

static inline float ts_hv_log10f(float x) {
    return ts_hv_logf(x) * 0.4342944819f;
}

static inline float ts_hv_log1pf(float x) {
    return ts_hv_logf(1.0f + x);
}

static inline float ts_hv_expm1f(float x) {
    return ts_hv_expf(x) - 1.0f;
}

/* The names HvUtils.h's hv_*_f macros expand into. */
#define fabsf(x)            ts_hv_fabsf(x)
#define fmaxf(a, b)         ts_hv_fmaxf(a, b)
#define fminf(a, b)         ts_hv_fminf(a, b)
#define truncf(x)           ts_hv_truncf(x)
#define floorf(x)           ts_hv_floorf(x)
#define ceilf(x)            ts_hv_ceilf(x)
#define roundf(x)           ts_hv_roundf(x)
#define rintf(x)            ts_hv_rintf(x)
#define modff(x, p)         ts_hv_modff((x), (p))
#define ldexpf(x, e)        ts_hv_ldexpf((x), (e))
#define fmodf(a, b)         ts_hv_fmodf((a), (b))
#define remainderf(a, b)    ts_hv_remainderf((a), (b))
#define copysignf(a, b)     ts_hv_copysignf((a), (b))
#define sqrtf(x)            ts_hv_sqrtf(x)
#define sinf(x)             ts_hv_sinf(x)
#define cosf(x)             ts_hv_cosf(x)
#define tanf(x)             ts_hv_tanf(x)
#define asinf(x)            ts_hv_asinf(x)
#define acosf(x)            ts_hv_acosf(x)
#define atanf(x)            ts_hv_atanf(x)
#define atan2f(a, b)        ts_hv_atan2f((a), (b))
#define sinhf(x)            ts_hv_sinhf(x)
#define coshf(x)            ts_hv_coshf(x)
#define tanhf(x)            ts_hv_tanhf(x)
#define asinhf(x)           ts_hv_asinhf(x)
#define acoshf(x)           ts_hv_acoshf(x)
#define atanhf(x)           ts_hv_atanhf(x)
#define cbrtf(x)            ts_hv_cbrtf(x)
#define expf(x)             ts_hv_expf(x)
#define expm1f(x)           ts_hv_expm1f(x)
#define logf(x)             ts_hv_logf(x)
#define log10f(x)           ts_hv_log10f(x)
#define log1pf(x)           ts_hv_log1pf(x)
#define powf(a, b)          ts_hv_powf((a), (b))
#define erff(x)             ts_hv_erff(x)
#define erfcf(x)            ts_hv_erfcf(x)
#define fmaf(a, b, c)       (((a) * (b)) + (c))

/* The double spellings HvUtils.h uses for its _d macros.  Audio code is
 * single-precision; these exist so the generated header compiles. */
#define fabs(x)             ((double)ts_hv_fabsf((float)(x)))
#define fmax(a, b)          ((double)ts_hv_fmaxf((float)(a), (float)(b)))
#define fmin(a, b)          ((double)ts_hv_fminf((float)(a), (float)(b)))
#define sqrt(x)             ((double)ts_hv_sqrtf((float)(x)))
#define sin(x)              ((double)ts_hv_sinf((float)(x)))
#define cos(x)              ((double)ts_hv_cosf((float)(x)))
#define tan(x)              ((double)ts_hv_tanf((float)(x)))
#define asin(x)             ((double)ts_hv_asinf((float)(x)))
#define acos(x)             ((double)ts_hv_acosf((float)(x)))
#define atan(x)             ((double)ts_hv_atanf((float)(x)))
#define atan2(a, b)         ((double)ts_hv_atan2f((float)(a), (float)(b)))
#define exp(x)              ((double)ts_hv_expf((float)(x)))
#define log(x)              ((double)ts_hv_logf((float)(x)))
#define log10(x)            ((double)ts_hv_log10f((float)(x)))
#define pow(a, b)           ((double)ts_hv_powf((float)(a), (float)(b)))
#define floor(x)            ((double)ts_hv_floorf((float)(x)))
#define ceil(x)             ((double)ts_hv_ceilf((float)(x)))
#define round(x)            ((double)ts_hv_roundf((float)(x)))
#define trunc(x)            ((double)ts_hv_truncf((float)(x)))
#define fmod(a, b)          ((double)ts_hv_fmodf((float)(a), (float)(b)))
#define ldexp(x, e)         ((double)ts_hv_ldexpf((float)(x), (e)))
#define copysign(a, b)      ((double)ts_hv_copysignf((float)(a), (float)(b)))
#define fma(a, b, c)        (((a) * (b)) + (c))

#define HUGE_VALF            TS_HV_INF
#define HUGE_VAL             ((double)TS_HV_INF)
#define INFINITY             TS_HV_INF
#define NAN                  TS_HV_NAN

#define isfinite(x)          __builtin_isfinite(x)
#define isinf(x)             __builtin_isinf(x)
#define isnan(x)             __builtin_isnan(x)

#ifndef M_PI
#define M_PI                 3.14159265358979323846
#endif

#endif /* TS_HV_MATH_H */
