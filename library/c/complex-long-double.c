/* What GCC calls on the Nano to multiply and divide complex numbers of long double. compiler-rt's, as muldc3.c and
 * divdc3.c for double, but those for 128 bits need whole numbers of 128 bits. */
#include <complex.h>
#include <math.h>
#include <stdbool.h>

long double complex __multc3(long double a, long double b, long double c, long double d);
long double complex __divtc3(long double a, long double b, long double c, long double d);

static long double complex join(long double real, long double imaginary)
{
    long double complex whole;

    __real__ whole = real;
    __imag__ whole = imaginary;
    return whole;
}

/* For a number with an infinite part: 1 for infinity, 0 for the rest, with its sign. */
static long double direction(long double number)
{
    return copysignl(isinf(number) ? 1 : 0, number);
}

static long double zero_if_nan(long double number)
{
    return isnan(number) ? copysignl(0, number) : number;
}

/* (a + ib) * (c + id). If both parts are NaN, it may still be infinity. */
long double complex __multc3(long double a, long double b, long double c, long double d)
{
    long double ac = a * c, bd = b * d, ad = a * d, bc = b * c;
    long double real = ac - bd, imaginary = ad + bc;
    bool infinite = false;

    if (!isnan(real) || !isnan(imaginary))
        return join(real, imaginary);
    if (isinf(a) || isinf(b)) {
        a = direction(a);
        b = direction(b);
        c = zero_if_nan(c);
        d = zero_if_nan(d);
        infinite = true;
    }
    if (isinf(c) || isinf(d)) {
        c = direction(c);
        d = direction(d);
        a = zero_if_nan(a);
        b = zero_if_nan(b);
        infinite = true;
    }
    if (!infinite && (isinf(ac) || isinf(bd) || isinf(ad) || isinf(bc))) { /* too large on the way */
        a = zero_if_nan(a);
        b = zero_if_nan(b);
        c = zero_if_nan(c);
        d = zero_if_nan(d);
        infinite = true;
    }
    if (infinite) {
        real = INFINITY * (a * c - b * d);
        imaginary = INFINITY * (a * d + b * c);
    }
    return join(real, imaginary);
}

/* (a + ib) / (c + id). The divisor is made about 1 first, so that its square is neither too large nor too small. */
long double complex __divtc3(long double a, long double b, long double c, long double d)
{
    long double size = logbl(fmaxl(fabsl(c), fabsl(d)));
    int exponent = 0;

    if (isfinite(size)) {
        exponent = (int)size;
        c = scalbnl(c, -exponent);
        d = scalbnl(d, -exponent);
    }

    long double square = c * c + d * d;
    long double real = scalbnl((a * c + b * d) / square, -exponent);
    long double imaginary = scalbnl((b * c - a * d) / square, -exponent);

    if (!isnan(real) || !isnan(imaginary))
        return join(real, imaginary);
    if (square == 0 && (!isnan(a) || !isnan(b))) {
        real = copysignl(INFINITY, c) * a;
        imaginary = copysignl(INFINITY, c) * b;
    } else if ((isinf(a) || isinf(b)) && isfinite(c) && isfinite(d)) {
        a = direction(a);
        b = direction(b);
        real = INFINITY * (a * c + b * d);
        imaginary = INFINITY * (b * c - a * d);
    } else if (isinf(size) && size > 0 && isfinite(a) && isfinite(b)) {
        c = direction(c);
        d = direction(d);
        real = 0 * (a * c + b * d);
        imaginary = 0 * (b * c - a * d);
    }
    return join(real, imaginary);
}
