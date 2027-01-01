/* Decimals from text and back, from core.1. Ends with 0, or with the line of what was wrong; in the table, with 10000 and
 * the place of the case, from 0. */
#define _GNU_SOURCE
#include <errno.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "c-children.h"

typedef struct {
    const char *text;
    int took;
    uint64_t bits;
    uint32_t float_bits;
    bool range, float_range; /* ERANGE */
} Case;

#include "c-decimals.h"

static uint64_t bits_of(double number)
{
    union {
        double number;
        uint64_t bits;
    } both = { number };

    return both.bits;
}

static uint32_t float_bits_of(float number)
{
    union {
        float number;
        uint32_t bits;
    } both = { number };

    return both.bits;
}

/* The same bits, but any NaN is as good as another. */
static bool is_same(double number, uint64_t bits)
{
    bool nan = (bits << 1) > (0x7ffull << 53);

    return nan ? isnan(number) : bits_of(number) == bits;
}

static bool is_same_float(float number, uint32_t bits)
{
    bool nan = (bits << 1) > (0xffu << 24);

    return nan ? isnan(number) : float_bits_of(number) == bits;
}

/* C leaves open whether a number that was too small, but not 0, is ERANGE: musl and the PC differ. */
static bool is_range(bool range, bool want, double number, double least)
{
    return range == want || (number != 0 && fabs(number) <= least);
}

static bool works(const Case *c)
{
    char *end, *float_end, *long_end;

    errno = 0;

    double number = strtod(c->text, &end);
    bool range = errno == ERANGE;

    errno = 0;

    float single = strtof(c->text, &float_end);
    bool float_range = errno == ERANGE;
    long double longer = strtold(c->text, &long_end);

    return is_same(number, c->bits) && is_range(range, c->range, number, DBL_MIN) && end == c->text + c->took &&
           is_same_float(single, c->float_bits) && is_range(float_range, c->float_range, single, FLT_MIN) &&
           float_end == end && is_same((double)longer, c->bits) && long_end == end;
}

static int table(void)
{
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
        if (!works(&cases[i])) {
            FILE *log = fopen("/dev/log", "w");

            if (log) {
                fprintf(log, "\"%.60s\": %a %a\n", cases[i].text, strtod(cases[i].text, NULL),
                        (double)strtof(cases[i].text, NULL));
                fclose(log);
            }
            return 10000 + (int)i;
        }
    return 0;
}

/* Written with 17 digits, and with all its bits, each number comes back. */
static int there_and_back(void)
{
    char text[40];

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        double number = strtod(cases[i].text, NULL);

        if (isnan(number))
            continue;
        snprintf(text, sizeof text, "%.17g", number);
        NEED(bits_of(strtod(text, NULL)) == bits_of(number));
        snprintf(text, sizeof text, "%a", number);
        NEED(bits_of(strtod(text, NULL)) == bits_of(number));
        snprintf(text, sizeof text, "%.9g", (double)strtof(cases[i].text, NULL));
        NEED(float_bits_of(strtof(text, NULL)) == float_bits_of(strtof(cases[i].text, NULL)));
    }
    return 0;
}

static int companions(void)
{
    int point = 9, sign = 9, exponent = 9;
    char text[32];

    NEED(atof("2.5x") == 2.5 && atof("x") == 0);
    NEED(strcmp(ecvt(-123.456, 5, &point, &sign), "12346") == 0 && point == 3 && sign != 0);
    NEED(strcmp(fcvt(123.456, 1, &point, &sign), "1235") == 0 && point == 3 && sign == 0);
    NEED(strcmp(fcvt(0.00123, 4, &point, &sign), "12") == 0 && point == -2);
    NEED(gcvt(0.25, 6, text) == text && strcmp(text, "0.25") == 0);

    NEED(frexp(-10.0, &exponent) == -0.625 && exponent == 4 && frexp(5e-324, &exponent) == 0.5 && exponent == -1073);
    NEED(scalbn(1.5, 10) == 1536 && scalbn(1.0, -1074) == 5e-324 && scalbn(1.0, 1024) == (double)INFINITY);
    NEED(fmod(-7.5, 2.0) == -1.5 && fmod(1e300, 3.0) == 0 && isnan(fmod(1.0, 0.0)));
    NEED(copysign(3.0, -0.0) == -3 && fabs(-2.5) == 2.5);
    return 0;
}

int main(void)
{
    NEED_WORKS(table());
    NEED_WORKS(there_and_back());
    NEED_WORKS(companions());
    return 0;
}
