/* What GCC calls on the Nano to divide a long double of 128 bits by another. GCC's own can't be in a shared library: it
 * reads a table at a fixed address. Bit by bit, as on paper: slow, and rarely used. Always rounds to the nearest. */
#include <stdbool.h>
#include <stdint.h>

/* The number is 1 bit of sign, 15 of exponent and 112 of fraction, whose 1 before the point isn't written. */
#define TOP_EXPONENT 0x7fff /* infinity, or NaN if the fraction isn't 0 */
#define BIAS         0x3fff
#define HIDDEN_ONE   0x10000u /* in the highest word */
#define DIGITS       113
#define EXTRA        2 /* digits more, for rounding */

/* The lowest word first. */
typedef struct {
    uint32_t words[4];
} Wide;

typedef union {
    _Float128 number;
    Wide bits;
} Number;

_Float128 __divtf3(_Float128 a, _Float128 b);

static bool is_zero(const Wide *w)
{
    return (w->words[0] | w->words[1] | w->words[2] | w->words[3]) == 0;
}

static bool is_less(const Wide *a, const Wide *b)
{
    for (int i = 3; i > 0; i--)
        if (a->words[i] != b->words[i])
            return a->words[i] < b->words[i];
    return a->words[0] < b->words[0];
}

static void subtract(Wide *from, const Wide *what)
{
    uint32_t borrow = 0;

    for (int i = 0; i < 4; i++) {
        uint64_t difference = (uint64_t)from->words[i] - what->words[i] - borrow;

        from->words[i] = (uint32_t)difference;
        borrow = difference >> 63;
    }
}

static void add_one(Wide *to)
{
    for (int i = 0; i < 4 && ++to->words[i] == 0; i++)
        ;
}

static void shift_left(Wide *w)
{
    for (int i = 3; i > 0; i--)
        w->words[i] = w->words[i] << 1 | w->words[i - 1] >> 31;
    w->words[0] <<= 1;
}

static void shift_right(Wide *w)
{
    for (int i = 0; i < 3; i++)
        w->words[i] = w->words[i] >> 1 | w->words[i + 1] << 31;
    w->words[3] >>= 1;
}

/* Takes the exponent out of a number that isn't 0, and leaves its 113 digits. For the smallest numbers, which have
 * fewer, it goes below 1. */
static int take_exponent(Wide *w)
{
    int exponent = w->words[3] >> 16;

    w->words[3] &= HIDDEN_ONE - 1;
    if (exponent > 0) {
        w->words[3] |= HIDDEN_ONE;
        return exponent;
    }
    for (exponent = 1; !(w->words[3] & HIDDEN_ONE); exponent--)
        shift_left(w);
    return exponent;
}

/* The DIGITS and EXTRA of a / b, which is from 1 to 2. The last one is also 1 if anything comes after it. */
static Wide divide_digits(Wide a, const Wide *b)
{
    Wide quotient = { { 0 } };

    for (int i = 0; i < DIGITS + EXTRA; i++) {
        shift_left(&quotient);
        if (!is_less(&a, b)) {
            subtract(&a, b);
            quotient.words[0] |= 1;
        }
        shift_left(&a);
    }
    if (!is_zero(&a))
        quotient.words[0] |= 1;
    return quotient;
}

/* The number with these digits and EXTRA, rounded once. */
static Wide put_together(Wide digits, int exponent)
{
    if (exponent >= TOP_EXPONENT)
        return (Wide){ { 0, 0, 0, (uint32_t)TOP_EXPONENT << 16 } };
    if (exponent < -DIGITS) /* 0, however much smaller */
        exponent = -DIGITS;
    for (; exponent < 1; exponent++) { /* too small for all the digits */
        uint32_t lost = digits.words[0] & 1;

        shift_right(&digits);
        digits.words[0] |= lost;
    }

    uint32_t extra = digits.words[0] & 3;

    for (int i = 0; i < EXTRA; i++)
        shift_right(&digits);
    if (extra > 2 || (extra == 2 && digits.words[0] & 1))
        add_one(&digits);
    /* The hidden 1 is added to the exponent: one that rounding moved up, or made out of a smallest number, counts too. */
    if (exponent > 1)
        digits.words[3] += (uint32_t)(exponent - 1) << 16;
    return digits;
}

_Float128 __divtf3(_Float128 a, _Float128 b)
{
    Number x = { a }, y = { b }, result = { .bits = { { 0 } } };
    uint32_t sign = (x.bits.words[3] ^ y.bits.words[3]) & 0x80000000;
    const Wide infinity = { { 0, 0, 0, (uint32_t)TOP_EXPONENT << 16 } };

    x.bits.words[3] &= 0x7fffffff;
    y.bits.words[3] &= 0x7fffffff;

    bool x_is_infinite = !is_less(&x.bits, &infinity), y_is_infinite = !is_less(&y.bits, &infinity); /* or NaN */
    bool x_is_zero = is_zero(&x.bits), y_is_zero = is_zero(&y.bits);

    if (is_less(&infinity, &x.bits) || is_less(&infinity, &y.bits) || (x_is_infinite && y_is_infinite) ||
        (x_is_zero && y_is_zero)) {
        result.bits.words[3] = (uint32_t)TOP_EXPONENT << 16 | 0x8000; /* NaN */
        return result.number;
    }
    if (x_is_infinite || y_is_zero) {
        result.bits = infinity;
    } else if (!x_is_zero && !y_is_infinite) {
        int exponent = take_exponent(&x.bits);

        exponent += BIAS - take_exponent(&y.bits);
        if (is_less(&x.bits, &y.bits)) {
            shift_left(&x.bits);
            exponent--;
        }
        result.bits = put_together(divide_digits(x.bits, &y.bits), exponent);
    }
    result.bits.words[3] |= sign;
    return result.number;
}
