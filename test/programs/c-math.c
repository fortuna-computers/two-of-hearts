/* math.h for float and double, from math.1. Ends with 0, or with the line of what was wrong; the log has each number of
 * the tables whose result is too far from the right one. With "T" it writes in the log how long some functions take. */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#include "c-children.h"

typedef struct {
    uint64_t number, result;
} OneRow;

typedef struct {
    uint32_t number, result;
} OneFloatRow;

typedef struct {
    uint64_t a, b, result;
} TwoRow;

typedef struct {
    uint32_t a, b, result;
} TwoFloatRow;

typedef struct {
    uint64_t a, b, c, result;
} ThreeRow;

typedef struct {
    uint32_t a, b, c, result;
} ThreeFloatRow;

/* The tolerances are in units of the last place. */
typedef struct {
    const char *name;
    double (*function)(double);
    float (*float_function)(float);
    unsigned tolerance, float_tolerance;
    const OneRow *rows;
    const OneFloatRow *float_rows;
    size_t count, float_count;
} One;

typedef struct {
    const char *name;
    double (*function)(double, double);
    float (*float_function)(float, float);
    unsigned tolerance, float_tolerance;
    const TwoRow *rows;
    const TwoFloatRow *float_rows;
    size_t count, float_count;
} Two;

#include "c-math.h"

#define COUNT(array) (sizeof(array) / sizeof(array)[0])
#define WRITTEN_MOST 20 /* of the wrong results, in the log */

static int wrong;

__attribute__((format(printf, 1, 2))) static void write_log(const char *format, ...)
{
    FILE *log = fopen("/dev/log", "w");
    va_list args;

    if (!log)
        return;
    va_start(args, format);
    vfprintf(log, format, args);
    va_end(args);
    fclose(log);
}

static double number_of(uint64_t bits)
{
    union {
        uint64_t bits;
        double number;
    } both = { bits };

    return both.number;
}

static uint64_t bits_of(double number)
{
    union {
        double number;
        uint64_t bits;
    } both = { number };

    return both.bits;
}

static float float_of(uint32_t bits)
{
    union {
        uint32_t bits;
        float number;
    } both = { bits };

    return both.number;
}

static uint32_t float_bits_of(float number)
{
    union {
        float number;
        uint32_t bits;
    } both = { number };

    return both.bits;
}

/* Any NaN is as good as another; 0 and infinity must be exact; else as many units of the last place away as this. */
static bool is_near(double number, uint64_t want, unsigned tolerance)
{
    uint64_t bits = bits_of(number), size = want & INT64_MAX;
    uint64_t away = bits > want ? bits - want : want - bits;

    if (size > 0x7ffull << 52)
        return (bits & INT64_MAX) > 0x7ffull << 52;
    return away <= (size == 0 || size == 0x7ffull << 52 ? 0 : tolerance);
}

static bool is_near_float(float number, uint32_t want, unsigned tolerance)
{
    uint32_t bits = float_bits_of(number), size = want & INT32_MAX;
    uint32_t away = bits > want ? bits - want : want - bits;

    if (size > 0xffu << 23)
        return (bits & INT32_MAX) > 0xffu << 23;
    return away <= (size == 0 || size == 0xffu << 23 ? 0 : tolerance);
}

static void check(const char *name, double a, double b, double number, uint64_t want, unsigned tolerance)
{
    if (!is_near(number, want, tolerance) && ++wrong <= WRITTEN_MOST)
        write_log("%s(%.17g, %.17g): %a, not %a\n", name, a, b, number, number_of(want));
}

static void check_float(const char *name, float a, float b, float number, uint32_t want, unsigned tolerance)
{
    if (!is_near_float(number, want, tolerance) && ++wrong <= WRITTEN_MOST)
        write_log("%sf(%.9g, %.9g): %a, not %a\n", name, (double)a, (double)b, (double)number, (double)float_of(want));
}

static int tables(void)
{
    for (const One *f = one_argument; f < one_argument + COUNT(one_argument); f++) {
        for (const OneRow *row = f->rows; row < f->rows + f->count; row++) {
            double number = number_of(row->number);

            check(f->name, number, 0, f->function(number), row->result, f->tolerance);
        }
        for (const OneFloatRow *row = f->float_rows; row < f->float_rows + f->float_count; row++) {
            float number = float_of(row->number);

            check_float(f->name, number, 0, f->float_function(number), row->result, f->float_tolerance);
        }
    }
    for (const Two *f = two_argument; f < two_argument + COUNT(two_argument); f++) {
        for (const TwoRow *row = f->rows; row < f->rows + f->count; row++) {
            double a = number_of(row->a), b = number_of(row->b);

            check(f->name, a, b, f->function(a, b), row->result, f->tolerance);
        }
        for (const TwoFloatRow *row = f->float_rows; row < f->float_rows + f->float_count; row++) {
            float a = float_of(row->a), b = float_of(row->b);

            check_float(f->name, a, b, f->float_function(a, b), row->result, f->float_tolerance);
        }
    }
    for (const ThreeRow *row = fma_rows; row < fma_rows + COUNT(fma_rows); row++) {
        double a = number_of(row->a), b = number_of(row->b);

        check("fma", a, b, fma(a, b, number_of(row->c)), row->result, 0);
    }
    for (const ThreeFloatRow *row = fma_float_rows; row < fma_float_rows + COUNT(fma_float_rows); row++) {
        float a = float_of(row->a), b = float_of(row->b);

        check_float("fma", a, b, fmaf(a, b, float_of(row->c)), row->result, 0);
    }
    if (wrong > 0)
        write_log("%d results are wrong\n", wrong);
    NEED(wrong == 0);
    return 0;
}

static int parts(void)
{
    int exponent = 9, quotient = 9;
    double whole = 9;
    float float_whole = 9;

    NEED(frexpf(-10.0f, &exponent) == -0.625f && exponent == 4 && frexpf(0x1p-149f, &exponent) == 0.5f && exponent == -148);
    NEED(ldexp(0.75, 4) == 12 && ldexp(1, -1074) == 0x1p-1074 && ldexp(1, 1024) == (double)INFINITY);
    NEED(ldexpf(0.75f, 4) == 12 && ldexpf(1, -149) == 0x1p-149f && ldexpf(1, 128) == INFINITY);
    NEED(scalbln(1.5, 10) == 1536 && scalblnf(1.5f, 10) == 1536 && scalbnf(1.5f, 10) == 1536);
    NEED(scalb(1.5, 3.0) == 12 && scalbf(1.5f, 3.0f) == 12 && isnan(scalb(1.5, 0.5)));

    NEED(modf(-3.75, &whole) == -0.75 && whole == -3 && modf(1e300, &whole) == 0 && whole == 1e300);
    NEED(modf(-(double)INFINITY, &whole) == 0 && whole == -(double)INFINITY);
    NEED(modff(-3.75f, &float_whole) == -0.75f && float_whole == -3);

    NEED(ilogb(10) == 3 && ilogb(0x1p-1074) == -1074 && ilogb(0) == FP_ILOGB0 && ilogb((double)INFINITY) == INT_MAX);
    NEED(ilogbf(10) == 3 && ilogbf(0x1p-149f) == -149 && ilogbf(0) == FP_ILOGB0);
    NEED(logb(10) == 3 && logb(0) == -(double)INFINITY && logbf(0x1p-149f) == -149);
    NEED(significand(10) == 1.25 && significandf(10) == 1.25f);

    NEED(remquo(29, 3, &quotient) == -1 && (quotient & 7) == 2 && quotient > 0);
    NEED(remquo(-29, 3, &quotient) == 1 && (-quotient & 7) == 2 && quotient < 0);
    NEED(remquof(29, 3, &quotient) == -1 && (quotient & 7) == 2);
    return 0;
}

static int comparisons(void)
{
    double none = nan("");

    NEED(fmax(1, 2) == 2 && fmin(1, 2) == 1 && fmax(none, 1) == 1 && fmin(1, none) == 1 && isnan(fmax(none, none)));
    NEED(fmaxf(1, 2) == 2 && fminf(1, 2) == 1 && fmaxf(nanf(""), 1) == 1 && fminf(1, nanf("")) == 1);
    NEED(!signbit(fmax(-0.0, 0.0)) && signbit(fmin(0.0, -0.0)) && !signbit(fmaxf(-0.0f, 0.0f)));
    NEED(fdim(5, 3) == 2 && fdim(3, 5) == 0 && isnan(fdim(none, 1)) && fdimf(5, 3) == 2 && fdimf(3, 5) == 0);
    NEED(copysignf(3, -0.0f) == -3 && fabsf(-2.5f) == 2.5f && !signbit(fabsf(-0.0f)));
    NEED(nextafterf(1, 2) == 1 + 0x1p-23f && nextafterf(0, -1) == -0x1p-149f && nextafterf(0x1.fffffep127f, INFINITY) == INFINITY);

    NEED(fpclassify(0.0) == FP_ZERO && fpclassify(0x1p-1074) == FP_SUBNORMAL && fpclassify(1.0) == FP_NORMAL);
    NEED(fpclassify(none) == FP_NAN && fpclassify((double)INFINITY) == FP_INFINITE);
    NEED(fpclassify(0x1p-149f) == FP_SUBNORMAL && fpclassify(1.0f) == FP_NORMAL && fpclassify(INFINITY) == FP_INFINITE);
    NEED(finite(1) && !finite(none) && finitef(1) && !finitef(INFINITY));
    NEED(isless(1.0, 2.0) && !isless(none, 2.0) && isunordered(none, 1.0));
    return 0;
}

/* At the limits of a long, which has 32 bits on the Nano, and of a long long. */
static int whole_numbers(void)
{
    NEED(lrint(0.5) == 0 && lrint(1.5) == 2 && lrint(-2.5) == -2 && lround(0.5) == 1 && lround(-2.5) == -3);
    NEED(lrintf(0.5f) == 0 && lrintf(1.5f) == 2 && lrintf(-2.5f) == -2 && lroundf(0.5f) == 1 && lroundf(-2.5f) == -3);
    NEED(llrint(0.5) == 0 && llrint(-2.5) == -2 && llround(0.5) == 1 && llround(-2.5) == -3);
    NEED(llrintf(1.5f) == 2 && llrintf(-2.5f) == -2 && llroundf(-2.5f) == -3);
    NEED(lround(0.49999999999999994) == 0 && llroundf(0.49999997f) == 0);

    NEED(lrint(2147483646.5) == 2147483646 && lrint(2147483647.25) == 2147483647 && lrint(-2147483648.5) == -2147483647 - 1);
    NEED(lround(2147483646.5) == 2147483647 && lround(2147483647.25) == 2147483647 && lround(-2147483648.25) == -2147483647 - 1);
    NEED(lrintf(2147483520.0f) == 2147483520 && lrintf(-2147483648.0f) == -2147483647 - 1);
    NEED(lroundf(2147483520.0f) == 2147483520 && lroundf(-2147483648.0f) == -2147483647 - 1);

    NEED(llrint(4503599627370495.5) == 4503599627370496 && llrint(4503599627370494.5) == 4503599627370494);
    NEED(llrint(9223372036854774784.0) == 9223372036854774784 && llrint(-0x1p63) == LLONG_MIN);
    NEED(llround(9223372036854774784.0) == 9223372036854774784 && llround(-0x1p63) == LLONG_MIN);
    NEED(llrintf(0x1.fffffep62f) == 9223371487098961920 && llroundf(-0x1p63f) == LLONG_MIN);
    return 0;
}

/* What the tables don't have: the functions with two results, those with another name, and the other Bessel's. */
static int companions(void)
{
    double numbers[] = { 0, 1, -2, 3, 4.5, 1000, 1e22 };
    int sign = 9;

    for (size_t i = 0; i < COUNT(numbers); i++) {
        double x = numbers[i], s, c;
        float float_s, float_c;

        sincos(x, &s, &c);
        NEED(s == sin(x) && c == cos(x));
        sincosf((float)x, &float_s, &float_c);
        NEED(float_s == sinf((float)x) && float_c == cosf((float)x));
    }

    NEED(lgamma(-0.5) > 1.26 && signgam == -1 && lgamma(0.5) > 0.57 && signgam == 1);
    NEED(lgamma_r(-1.5, &sign) > 0.86 && sign == 1 && lgammaf_r(-0.5f, &sign) > 1.26f && sign == -1);
    NEED(lgammaf(-0.5f) > 1.26f && signgam == -1);
    NEED(pow10(3) == 1000 && pow10f(3) == 1000 && drem(5, 2) == 1 && dremf(5, 2) == 1);

    for (size_t i = 1; i < COUNT(numbers) - 1; i++) { /* of three in a row, each says the next one */
        double x = fabs(numbers[i]);

        for (int n = 1; n < 6; n++) {
            double scale = fabs(2 * n / x * jn(n, x)) + 1e-3, other = fabs(2 * n / x * yn(n, x)) + 1e-3;

            NEED(fabs(jn(n - 1, x) + jn(n + 1, x) - 2 * n / x * jn(n, x)) < 1e-13 * scale);
            NEED(fabs(yn(n - 1, x) + yn(n + 1, x) - 2 * n / x * yn(n, x)) < 1e-13 * other);
            NEED(fabsf(jnf(n, (float)x) - (float)jn(n, x)) < 1e-6f);
            NEED(fabsf(ynf(n, (float)x) - (float)yn(n, x)) < 1e-5f * (1 + fabsf((float)yn(n, x))));
        }
        NEED(jn(0, x) == j0(x) && jn(1, x) == j1(x) && jn(-3, x) == -jn(3, x) && yn(0, x) == y0(x));
    }
    NEED(y0(0) == -(double)INFINITY && isnan(y1(-1)) && isnan(yn(2, -1)));

    errno = 0;
    NEED(isnan(sqrt(-1)) && isinf(log(0)) && errno == 0); /* musl's never set it */
    return 0;
}

static int64_t now(void)
{
    int64_t time = 0;

    b2h_clock_uptime(&time);
    return time;
}

/* As a game calls them: one after the other, each with another number. */
#define TIMES 5000
#define MEASURE(type, start, step, call)                                                             \
    do {                                                                                             \
        volatile type result;                                                                        \
        type x = start;                                                                              \
        int64_t before = now();                                                                      \
                                                                                                     \
        for (int i = 0; i < TIMES; i++, x += step)                                                   \
            result = call;                                                                           \
        (void)result;                                                                                \
        write_log("%s: %d ns\n", #call, (int)((now() - before) * 1000 / TIMES));                     \
    } while (0)

static void times(void)
{
    MEASURE(float, 0.1f, 0.0005f, x);
    MEASURE(double, 0.1, 0.0005, x);
    MEASURE(float, 0.1f, 0.0005f, sinf(x));
    MEASURE(double, 0.1, 0.0005, sin(x));
    MEASURE(float, 0.1f, 0.0005f, sqrtf(x));
    MEASURE(double, 0.1, 0.0005, sqrt(x));
    MEASURE(float, 0.1f, 0.0005f, powf(x, 1.7f));
    MEASURE(double, 0.1, 0.0005, pow(x, 1.7));
}

int main(int argc, char **argv)
{
    if (argc > 1 && argv[1][0] == 'T') {
        times();
        return 0;
    }
    NEED_WORKS(parts());
    NEED_WORKS(comparisons());
    NEED_WORKS(whole_numbers());
    NEED_WORKS(companions());
    NEED_WORKS(tables());
    return 0;
}
