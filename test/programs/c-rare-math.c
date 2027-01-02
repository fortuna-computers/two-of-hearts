/* rare-math.1: long double and complex numbers. Ends with 0, or with the line of what was wrong; the log has each number
 * of the tables whose result is too far from the right one. With "T" it writes in the log how long some functions take.
 *
 * long double has 128 bits on the Nano and on AArch64, and 80 on x86-64. */
#define _GNU_SOURCE
#include <complex.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#include "c-children.h"

#ifdef __riscv
#define divide(a, b) ((a) / (b)) /* the library has it */
#else
/* The Nano's division, also tested here, on other processors. */
#define __divtf3 divide
#include "../../library/c/divide-long-double.c"
#undef __divtf3
#endif

/* The bits of a number of 128, the lowest word first. */
typedef struct {
    uint32_t words[4];
} Bits;

typedef struct {
    Bits a, b, quotient;
} Division;

typedef struct {
    Bits a, b, sum, difference, product;
    int order; /* -1, 0 or 1; 2 if one of them is no number */
} Calculation;

/* musl has some functions only with the precision of double where long double has 128 bits. */
typedef enum {
    LIKE_LONG_DOUBLE,
    LIKE_DOUBLE_ON_128_BITS,
} Precision;

typedef struct {
    const char *name;
    long double (*one)(long double);
    long double (*two)(long double, long double);
    Precision precision;
    long double a, b, result;
} Row;

typedef struct {
    const char *name;
    double complex (*one)(double complex);
    float complex (*float_one)(float complex);
    long double complex (*long_one)(long double complex);
    double complex (*two)(double complex, double complex);
    float complex (*float_two)(float complex, float complex);
    long double complex (*long_two)(long double complex, long double complex);
    double real, imaginary, real_b, imaginary_b, real_result, imaginary_result;
} ComplexRow;

#include "c-rare-math.h"

#define COUNT(array) (sizeof(array) / sizeof(array)[0])
#define WRITTEN_MOST 20 /* of the wrong results, in the log */
#define INFINITE     ((double)INFINITY)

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

static _Float128 number_of(Bits bits)
{
    union {
        Bits bits;
        _Float128 number;
    } both = { bits };

    return both.number;
}

/* To the last bit, but any NaN is as good as another. */
static void check_bits(const char *what, size_t place, _Float128 number, Bits want)
{
    union {
        _Float128 number;
        Bits bits;
    } both = { number };
    const uint32_t *is = both.bits.words, *be = want.words;
    bool right = memcmp(is, be, sizeof want) == 0;

    if ((be[3] & 0x7fffffff) > 0x7fff0000)
        right = (is[3] & 0x7fffffff) > 0x7fff0000;
    if (!right && ++wrong <= WRITTEN_MOST)
        write_log("%s %d: %08x %08x %08x %08x, not %08x %08x %08x %08x\n", what, (int)place, (unsigned)is[3],
                  (unsigned)is[2], (unsigned)is[1], (unsigned)is[0], (unsigned)be[3], (unsigned)be[2], (unsigned)be[1],
                  (unsigned)be[0]);
}

static int divide_numbers(void)
{
    for (size_t i = 0; i < COUNT(divisions); i++)
        check_bits("division", i, divide(number_of(divisions[i].a), number_of(divisions[i].b)), divisions[i].quotient);
    NEED(wrong == 0);
    return 0;
}

/* Where long double has 128 bits, it is what GCC's functions calculate with. */
static int calculate(void)
{
#if LDBL_MANT_DIG == 113
    for (size_t i = 0; i < COUNT(calculations); i++) {
        const Calculation *c = &calculations[i];
        long double a = number_of(c->a), b = number_of(c->b);

        check_bits("sum", i, a + b, c->sum);
        check_bits("difference", i, a - b, c->difference);
        check_bits("product", i, a * b, c->product);
        if ((a < b) != (c->order == -1) || (a <= b) != (c->order == -1 || c->order == 0) || (a == b) != (c->order == 0) ||
            (a > b) != (c->order == 1) || (a >= b) != (c->order == 1 || c->order == 0) || (a != b) != (c->order != 0) ||
            isunordered(a, b) != (c->order == 2)) {
            wrong++;
            write_log("comparison %d is wrong\n", (int)i);
        }
    }
    NEED(wrong == 0);
#endif
    return 0;
}

/* Volatile, so that it is the program that turns one into the other. */
static int conversions(void)
{
    volatile long double number = -3.75L, large = 0x1.fffffffffffffffcp62L, over = 0x1.fffffffep31L;
    volatile int whole = INT_MIN;
    volatile unsigned natural = UINT_MAX;
    volatile long long long_whole = LLONG_MIN + 1;
    volatile unsigned long long long_natural = ULLONG_MAX;
    volatile float small = 0x1p-149f;
    volatile double least = 0x1p-1074;

    NEED((int)number == -3 && (long long)number == -3 && (unsigned)-number == 3 && (unsigned long long)-number == 3);
    NEED((long long)large == LLONG_MAX && (unsigned long long)(2 * large) == ULLONG_MAX - 1 && (unsigned)over == UINT_MAX);
    NEED((long double)whole == -0x1p31L && (long double)natural == 0xffffffffp0L);
    NEED((long double)long_whole == -0x7fffffffffffffffp0L && (long double)long_natural == 0xffffffffffffffffp0L);
    NEED((long double)small == 0x1p-149L && (long double)least == 0x1p-1074L);

    number = 0x1.000001p0L; /* a tie, which goes to the even one; and just above it */
    NEED((float)number == 1);
    number += 0x1p-60L;
    NEED((float)number == 0x1.000002p0f);
    number = 0x1p-16400L;
    NEED(number > 0 && (float)number == 0 && (double)number == 0);
    number = -0x1p16000L;
    NEED((float)number == -INFINITY && (double)number == -INFINITE);
    return 0;
}

static int functions(void)
{
    const long double exact = LDBL_MANT_DIG == 113 ? 1e-30L : 1e-17L, as_double = LDBL_MANT_DIG == 113 ? 1e-15L : exact;

    for (const Row *row = rows; row < rows + COUNT(rows); row++) {
        long double is = row->one ? row->one(row->a) : row->two(row->a, row->b);
        long double away = fabsl((is - row->result) / row->result);

        if (!(away <= (row->precision == LIKE_LONG_DOUBLE ? exact : as_double)) && ++wrong <= WRITTEN_MOST)
            write_log("%s(%.17g, %.17g): %.17g, away by %.3g of it\n", row->name, (double)row->a, (double)row->b, (double)is,
                      (double)away);
    }
    NEED(wrong == 0);
    return 0;
}

/* Those that give whole numbers, and those that take a number apart. */
static int parts(void)
{
    const long double e = LDBL_EPSILON, half = 4503599627370496.5L; /* more digits than a double has */
    long double whole = 9, s, c;
    int exponent = 9, sign = 9;

    NEED(floorl(-2.5L) == -3 && ceill(-2.5L) == -2 && truncl(-2.5L) == -2 && roundl(-2.5L) == -3 && rintl(-2.5L) == -2);
    NEED(floorl(half) == half - 0.5L && ceill(half) == half + 0.5L && truncl(half) == half - 0.5L);
    NEED(roundl(half) == half + 0.5L && rintl(half) == half - 0.5L && nearbyintl(half + 1) == half + 1.5L);
    NEED(floorl(1 - e / 2) == 0 && ceill(1 + e) == 2 && signbit(ceill(-0.5L)) && isnan(floorl(nanl(""))));
    NEED(lrintl(2.5L) == 2 && lroundl(2.5L) == 3 && lrintl(-2147483648.25L) == -2147483647 - 1);
    NEED(llrintl(half) == 4503599627370496 && llroundl(half) == 4503599627370497);
    NEED(llrintl(9223372036854775806.5L) == 9223372036854775806 && llroundl(-9223372036854775807.0L) == -LLONG_MAX);

    NEED(modfl(-half, &whole) == -0.5L && whole == -half + 0.5L && modfl(-INFINITE, &whole) == 0 && whole == -INFINITE);
    NEED(frexpl(-10, &exponent) == -0.625L && exponent == 4);
    NEED(frexpl(0x1p-16445L, &exponent) == 0.5L && exponent == -16444);
    NEED(ldexpl(0.75L, 4) == 12 && scalbnl(1, -16445) == 0x1p-16445L && scalblnl(1, 16384) == INFINITE);
    NEED(ilogbl(10) == 3 && ilogbl(0) == FP_ILOGB0 && logbl(0x1p-16445L) == -16445 && logbl(0) == -INFINITE);

    NEED(fmodl(-7.5L, 2) == -1.5L && remainderl(-7.5L, 2) == 0.5L && fmodl(0x1p16000L, 3) == 1);
    NEED(remquol(-29, 3, &exponent) == 1 && (-exponent & 7) == 2 && exponent < 0);
    NEED(fmal(1 + e, 1 + e, -1 - 2 * e) == e * e && fmal(3, 4, 5) == 17 && fmal(1 + e, 1 - e, -1) == -e * e);
    NEED(fmaxl(1, 1 + e) == 1 + e && fminl(nanl(""), 1) == 1 && fdiml(5, 3) == 2 && fdiml(3, 5) == 0);
    NEED(copysignl(3, -0.0L) == -3 && fabsl(-1 - e) == 1 + e);
    NEED(nextafterl(1, 2) == 1 + e && nextafterl(0, -1) == -LDBL_TRUE_MIN && nextafterl(LDBL_MAX, INFINITE) == INFINITE);
    NEED(nexttoward(1, 1 + e) == 1 + DBL_EPSILON && nexttowardf(1, 1 - e) == 1 - FLT_EPSILON / 2 && nexttoward(1, 1) == 1);
    NEED(nexttowardl(1, 0) == 1 - e / 2);

    NEED(fpclassify(0.0L) == FP_ZERO && fpclassify(LDBL_TRUE_MIN) == FP_SUBNORMAL && fpclassify(1.0L) == FP_NORMAL);
    NEED(fpclassify(nanl("")) == FP_NAN && fpclassify((long double)INFINITY) == FP_INFINITE);

    sincosl(1e22L, &s, &c);
    NEED(s == sinl(1e22L) && c == cosl(1e22L) && lgammal_r(-0.5L, &sign) > 1.26L && sign == -1);
    NEED(isnan(sqrtl(-1)) && logl(0) == -INFINITE && isnan(sinl(INFINITE)) && expl(-INFINITE) == 0 && powl(0, 0) == 1);
    return 0;
}

static void check_complex(const ComplexRow *row, const char *kind, double complex is, double tolerance)
{
    double complex want = CMPLX(row->real_result, row->imaginary_result);

    if (!(cabs(is - want) <= tolerance * cabs(want)) && ++wrong <= WRITTEN_MOST)
        write_log("%s%s(%g + %gi): %.17g + %.17gi, not %.17g + %.17gi\n", row->name, kind, row->real, row->imaginary,
                  creal(is), cimag(is), creal(want), cimag(want));
}

static int complex_functions(void)
{
    for (const ComplexRow *row = complex_rows; row < complex_rows + COUNT(complex_rows); row++) {
        double complex z = CMPLX(row->real, row->imaginary), w = CMPLX(row->real_b, row->imaginary_b);
        bool one = row->one != NULL;

        check_complex(row, "", one ? row->one(z) : row->two(z, w), 1e-14);
        check_complex(row, "f", one ? row->float_one((float complex)z) : row->float_two((float complex)z, (float complex)w),
                      2e-6);
        check_complex(row, "l", (double complex)(one ? row->long_one(z) : row->long_two(z, w)), 1e-14);
    }
    NEED(wrong == 0);

    NEED(cabs(3 + 4 * I) == 5 && cabsf(3 + 4 * I) == 5 && cabsl(3 + 4 * I) == 5);
    NEED(carg(-1) == M_PI && cargf(-1) == (float)M_PI && cargl(-1) == 2 * acosl(0));
    NEED(creal(conj(1 + 2 * I)) == 1 && cimagf(conjf(1 + 2 * I)) == -2 && cimagl(conjl(1 + 2 * I)) == -2);
    NEED(creall(3 + 4 * I) == 3 && crealf(3 + 4 * I) == 3 && cimag(3 + 4 * I) == 4);
    NEED(creal(cproj(CMPLX(-INFINITE, 1))) == INFINITE && crealf(cprojf(CMPLXF(-INFINITY, 1))) == INFINITY);
    NEED(creall(cprojl(CMPLXL(1, -INFINITE))) == INFINITE && cprojl(1 + 2 * I) == 1 + 2 * I);
    return 0;
}

/* What GCC calls to multiply and divide them, also where the parts alone would give NaN. */
#define CHECK_ARITHMETIC(name, type, make, LARGE)                                                       \
    static int name(void)                                                                               \
    {                                                                                                   \
        volatile type complex a = 1 + 2 * I, b = 3 - 4 * I, zero = 0, large = make(LARGE, LARGE);       \
        volatile type complex infinite = make(INFINITY, NAN), up = make(0, INFINITY);                   \
                                                                                                        \
        NEED(a * b == 11 + 2 * I && (11 + 2 * I) / b == a && a / (type complex)2 == 0.5f + I);          \
        NEED(isinf(creal##make(infinite * a)) || isinf(cimag##make(infinite * a)));                     \
        NEED(isinf(cimag##make(up * (type complex)2)) && isinf(creal##make(a * infinite)));             \
        NEED(isinf(creal##make(large * large)) || isinf(cimag##make(large * large)));                   \
        NEED(large / large == 1 && isinf(creal##make(a / zero)) && a / up == 0);                        \
        NEED(isinf(creal##make(infinite / a)) && isnan(creal##make(zero / zero)));                      \
        return 0;                                                                                       \
    }
#define crealCMPLX  creal
#define cimagCMPLX  cimag
#define crealCMPLXF crealf
#define cimagCMPLXF cimagf
#define crealCMPLXL creall
#define cimagCMPLXL cimagl

CHECK_ARITHMETIC(complex_arithmetic, double, CMPLX, 0x1p1000)
CHECK_ARITHMETIC(complex_float_arithmetic, float, CMPLXF, 0x1p120f)
CHECK_ARITHMETIC(complex_long_arithmetic, long double, CMPLXL, 0x1p16000L)

static int64_t now(void)
{
    int64_t time = 0;

    b2h_clock_uptime(&time);
    return time;
}

#define TIMES 2000
#define MEASURE(start, step, call)                                                                   \
    do {                                                                                             \
        volatile long double result;                                                                 \
        long double x = start;                                                                       \
        int64_t before = now();                                                                      \
                                                                                                     \
        for (int i = 0; i < TIMES; i++, x += step)                                                   \
            result = call;                                                                           \
        (void)result;                                                                                \
        write_log("%s: %d ns\n", #call, (int)((now() - before) * 1000 / TIMES));                     \
    } while (0)

static void times(void)
{
    MEASURE(0.1L, 0.0005L, x); /* one addition */
    MEASURE(0.1L, 0.0005L, x * x);
    MEASURE(0.1L, 0.0005L, 3 / x);
    MEASURE(0.1L, 0.0005L, sqrtl(x));
    MEASURE(0.1L, 0.0005L, sinl(x));
    MEASURE(0.1L, 0.0005L, expl(x));
}

int main(int argc, char **argv)
{
    if (argc > 1 && argv[1][0] == 'T') {
        times();
        return 0;
    }
    NEED_WORKS(divide_numbers());
    NEED_WORKS(calculate());
    NEED_WORKS(conversions());
    NEED_WORKS(parts());
    NEED_WORKS(complex_arithmetic());
    NEED_WORKS(complex_float_arithmetic());
    NEED_WORKS(complex_long_arithmetic());
    NEED_WORKS(functions());
    NEED_WORKS(complex_functions());
    return 0;
}
