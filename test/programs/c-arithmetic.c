/* What the processor calculates, or GCC's functions in its place: 64 bits and double, against what Python gives
 * (c-arithmetic.py). Ends with 0, or with the line of what was wrong and its number. With the argument "d" or "n" it
 * only repeats a division, or nothing, for the test to measure. */
#include <stdint.h>
#include <string.h>

typedef struct {
    uint64_t a, b, sum, difference, product, quotient;
    int order; /* of a and b: -1, 0, 1, or 3 when one is NaN */
} DecimalPair;

typedef struct {
    int64_t a, b, product, quotient, rest; /* quotient and rest are 0 when b is 0 */
    uint64_t unsigned_quotient, unsigned_rest;
} WholePair;

/* As a signed number and as an unsigned one; the last two from its low 32 bits. */
typedef struct {
    int64_t whole;
    uint64_t as_double, unsigned_as_double;
    uint32_t as_float, unsigned_as_float;
    uint64_t low_as_double, unsigned_low_as_double;
} FromWhole;

typedef struct {
    uint64_t decimal;
    uint32_t as_float;
    uint64_t whole;
    int fits; /* 1: in int32_t, 2: uint32_t, 4: int64_t, 8: uint64_t */
} FromDecimal;

#include "c-arithmetic.h"

#define COUNT(list) (sizeof(list) / sizeof(list)[0])
/* The line and, in the last three digits, the place in the table. */
#define NEED(condition)                        \
    do {                                       \
        if (!(condition))                      \
            return __LINE__ * 1000 + (int)i;   \
    } while (0)

static double decimal(uint64_t bits)
{
    double value;

    memcpy(&value, &bits, sizeof value);
    return value;
}

/* A NaN may have any of its many bits. */
static int is(double value, uint64_t bits)
{
    uint64_t own;

    memcpy(&own, &value, sizeof own);
    return own == bits || ((own & INT64_MAX) > 0x7ff0000000000000 && (bits & INT64_MAX) > 0x7ff0000000000000);
}

static int is_float(float value, uint32_t bits)
{
    uint32_t own;

    memcpy(&own, &value, sizeof own);
    return own == bits || ((own & INT32_MAX) > 0x7f800000 && (bits & INT32_MAX) > 0x7f800000);
}

/* The operands are volatile here and below, or GCC would calculate while it compiles. */
static int check_decimals(void)
{
    for (size_t i = 0; i < COUNT(decimal_pairs); i++) {
        const DecimalPair *pair = &decimal_pairs[i];
        volatile double a = decimal(pair->a), b = decimal(pair->b);

        NEED(is(a + b, pair->sum));
        NEED(is(a - b, pair->difference));
        NEED(is(a * b, pair->product));
        NEED(is(a / b, pair->quotient));
        NEED(is(-a, pair->a ^ (uint64_t)INT64_MIN));
        NEED((a == b) == (pair->order == 0));
        NEED((a != b) == (pair->order != 0));
        NEED((a < b) == (pair->order == -1));
        NEED((a <= b) == (pair->order == -1 || pair->order == 0));
        NEED((a > b) == (pair->order == 1));
        NEED((a >= b) == (pair->order == 1 || pair->order == 0));
        NEED(!__builtin_isunordered(a, b) == (pair->order != 3));
    }
    return 0;
}

static int check_wholes(void)
{
    for (size_t i = 0; i < COUNT(whole_pairs); i++) {
        const WholePair *pair = &whole_pairs[i];
        volatile int64_t a = pair->a, b = pair->b;
        volatile uint64_t ua = (uint64_t)pair->a, ub = (uint64_t)pair->b;

        NEED(ua * ub == (uint64_t)pair->product);
        NEED((a < b) == (pair->a < pair->b) && (a == b) == (pair->a == pair->b));
        NEED((ua < ub) == (pair->a < 0 ? pair->b < 0 && pair->a < pair->b : pair->b < 0 || pair->a < pair->b));
        if (b == 0)
            continue;
        NEED(ua / ub == pair->unsigned_quotient);
        NEED(ua % ub == pair->unsigned_rest);
        if (a == INT64_MIN && b == -1)
            continue; /* C doesn't define it: the result has no room */
        NEED(a / b == pair->quotient);
        NEED(a % b == pair->rest);
    }
    return 0;
}

/* Against the same with two halves of 32 bits, which the processor has. */
static int check_bits(void)
{
    const uint64_t values[] = { 1, 0x8000000000000000, 0x123456789abcdef0, 0xffffffff00000000, 0x80000001, UINT64_MAX };

    for (size_t i = 0; i < COUNT(values); i++) {
        volatile uint64_t value = values[i];
        uint32_t high = (uint32_t)(values[i] >> 32), low = (uint32_t)values[i];
        int first = -1, last = -1, ones = 0;

        for (int bit = 0; bit < 64; bit++)
            if ((bit < 32 ? low >> bit : high >> (bit - 32)) & 1) {
                first = first < 0 ? bit : first;
                last = bit;
                ones++;
            }
        NEED(__builtin_ctzll(value) == first && __builtin_clzll(value) == 63 - last);
        NEED(__builtin_ffsll((long long)value) == first + 1);
        NEED(__builtin_popcountll(value) == ones && __builtin_parityll(value) == ones % 2);
        if (low != 0) {
            volatile uint32_t half = low;

            NEED(__builtin_ctz(half) == first && __builtin_clz(half) == __builtin_clzll(half) - 32);
            NEED(__builtin_popcount(half) + __builtin_popcount(high) == ones);
        }
        for (volatile int by = 1; by < 64; by++) {
            uint64_t left = by < 32 ? (uint64_t)(high << by | low >> (32 - by)) << 32 | low << by
                                    : (uint64_t)(low << (by - 32)) << 32;
            uint64_t right = by < 32 ? (uint64_t)(high >> by) << 32 | (low >> by | high << (32 - by))
                                     : high >> (by - 32);
            uint64_t signs = high >> 31 ? ~(UINT64_MAX >> 1 >> (by - 1)) : 0;

            NEED(value << by == left && value >> by == right);
            NEED((uint64_t)((int64_t)value >> by) == (right | signs));
        }
    }
    return 0;
}

static int check_from_wholes(void)
{
    for (size_t i = 0; i < COUNT(from_wholes); i++) {
        const FromWhole *from = &from_wholes[i];
        volatile int64_t whole = from->whole;
        volatile uint64_t positive = (uint64_t)from->whole;
        volatile int32_t low = (int32_t)from->whole;
        volatile uint32_t positive_low = (uint32_t)from->whole;

        NEED(is((double)whole, from->as_double) && is((double)positive, from->unsigned_as_double));
        NEED(is_float((float)whole, from->as_float) && is_float((float)positive, from->unsigned_as_float));
        NEED(is(low, from->low_as_double) && is(positive_low, from->unsigned_low_as_double));
    }
    return 0;
}

static int check_from_decimals(void)
{
    for (size_t i = 0; i < COUNT(from_decimals); i++) {
        const FromDecimal *from = &from_decimals[i];
        volatile double value = decimal(from->decimal);
        volatile float small = (float)value;

        NEED(is_float(small, from->as_float));
        NEED(!(from->fits & 1) || (int32_t)value == (int32_t)from->whole);
        NEED(!(from->fits & 2) || (uint32_t)value == (uint32_t)from->whole);
        NEED(!(from->fits & 4) || (int64_t)value == (int64_t)from->whole);
        NEED(!(from->fits & 8) || (uint64_t)value == from->whole);
        if ((double)small == value) { /* then the float has the same whole part, and the way back is tried too */
            NEED(!(from->fits & 4) || (int64_t)small == (int64_t)from->whole);
            NEED(!(from->fits & 8) || (uint64_t)small == from->whole);
        }
    }
    return 0;
}

static int repeat(int divides)
{
    volatile double a = 1e10 / 3, b = 7.1, result = 0;

    for (volatile int i = 0; i < 100000; i++)
        result = divides ? a / b : a;
    return result == 0;
}

int main(int count, char **args)
{
    int (*const checks[])(void) = { check_decimals, check_wholes, check_bits, check_from_wholes, check_from_decimals };

    if (count > 1 && args[1][0] != '\0')
        return repeat(args[1][0] == 'd');
    for (size_t i = 0; i < COUNT(checks); i++) {
        int wrong = checks[i]();

        if (wrong != 0)
            return wrong;
    }
    return 0;
}
