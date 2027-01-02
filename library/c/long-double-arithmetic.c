/* What GCC calls on the Nano to calculate with long double, which has 128 bits there, for rare-math.1 and for programs.
 * The work is done by GCC's own library, which the Makefile links here under these other names (LONG_DOUBLE_ARITHMETIC).
 * Dividing is in divide-long-double.c, and to and from double in long-double.c, in core.1. */

/* FROM_TWO(RESULT, NAME) and FROM_ONE(RESULT, NAME, NUMBER) define __NAME, which is libgcc__NAME. */
#define FROM_TWO(result, name)                                   \
    result libgcc__##name(long double, long double);             \
    result __##name(long double, long double);                   \
    result __##name(long double a, long double b)                \
    {                                                            \
        return libgcc__##name(a, b);                             \
    }

#define FROM_ONE(result, name, number)                           \
    result libgcc__##name(number);                               \
    result __##name(number);                                     \
    result __##name(number a)                                    \
    {                                                            \
        return libgcc__##name(a);                                \
    }

FROM_TWO(long double, addtf3)
FROM_TWO(long double, subtf3)
FROM_TWO(long double, multf3)

/* Each answers by comparing its result with 0, as in a < b. */
FROM_TWO(int, eqtf2)
FROM_TWO(int, netf2)
FROM_TWO(int, lttf2)
FROM_TWO(int, letf2)
FROM_TWO(int, gttf2)
FROM_TWO(int, getf2)
FROM_TWO(int, unordtf2)

FROM_ONE(long double, extendsftf2, float)
FROM_ONE(float, trunctfsf2, long double)
FROM_ONE(int, fixtfsi, long double)
FROM_ONE(unsigned, fixunstfsi, long double)
FROM_ONE(long long, fixtfdi, long double)
FROM_ONE(unsigned long long, fixunstfdi, long double)
FROM_ONE(long double, floatsitf, int)
FROM_ONE(long double, floatunsitf, unsigned)
FROM_ONE(long double, floatditf, long long)
FROM_ONE(long double, floatunditf, unsigned long long)
