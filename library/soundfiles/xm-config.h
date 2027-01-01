/* How libxm is built, and the three functions of <math.h> that it calls. Hidden: for libxm-*.c, which include libxm's
 * files after it, and for xmfile.c, since xm.h reads some of the options. */
#ifndef XM_CONFIG_H
#define XM_CONFIG_H

#define NDEBUG 1 /* as its author releases it: its asserts are then hints for the compiler */

#define XM_VERBOSE                 0
#define XM_LINEAR_INTERPOLATION    1
#define XM_RAMPING                 1
#define XM_LIBXM_DELTA_SAMPLES     1
#define XM_STRINGS                 1
#define XM_TIMING_FUNCTIONS        0
#define XM_MUTING_FUNCTIONS        0
#define XM_SAMPLE_RATE             0 /* set while it runs, by xm_set_sample_rate */
#define XM_MICROSTEP_BITS          12
#define XM_PANNING_TYPE            8 /* full stereo */
#define XM_LOOPING_TYPE            2 /* set while it runs, by xm_set_max_loop_count */
#define XM_DISABLED_EFFECTS        0ULL
#define XM_DISABLED_VOLUME_EFFECTS 0ULL
#define XM_DISABLED_FEATURES       0ULL

/* Only for its declarations, which must come before the names are changed below. math.1 isn't used: it is 95 KB, and its
 * exp2f calculates in double, which the P4 does in software, for each channel and tick. */
#include <math.h>
#include <stdint.h>
#include <string.h>

/* 2 to the x. Error under 1e-5 of the result, far below what a pitch can show. */
static inline float xm_exp2f(float x)
{
    if (x < -126.f)
        return 0.f;
    if (x > 126.f)
        x = 126.f;

    float whole = (float)(int)x;

    if (whole > x)
        whole -= 1.f;

    float f = x - whole; /* 0 <= f < 1 */
    float part = 1.f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f
                     + f * (0.00961813f + f * (0.00133336f + f * 0.00015404f)))));
    uint32_t bits = (uint32_t)((int)whole + 127) << 23; /* 2 to the whole */
    float scale;

    memcpy(&scale, &bits, sizeof scale);
    return part * scale;
}

/* Error under 1e-5. Of 0, of less, and of what is too small to have all its bits: -126. */
static inline float xm_log2f(float x)
{
    if (!(x >= 0x1p-126f))
        return -126.f;

    uint32_t bits;
    float m;

    memcpy(&bits, &x, sizeof bits);

    int exponent = (int)(bits >> 23) - 127;

    bits = (bits & 0x7fffff) | 0x3f800000;
    memcpy(&m, &bits, sizeof m); /* 1 <= m < 2 */
    if (m > 1.41421356f) {       /* nearer to 1, where the series needs few terms */
        m *= .5f;
        exponent++;
    }

    float s = (m - 1.f) / (m + 1.f), s2 = s * s;

    return (float)exponent + s * (2.88539008f + s2 * (0.96179669f + s2 * (0.57707802f + s2 * 0.41219858f)));
}

/* An instruction on all our processors. Compiled with -fno-math-errno: otherwise GCC adds a call to the real one. */
static inline float xm_sqrtf(float x)
{
    return __builtin_sqrtf(x);
}

#define exp2f(x) xm_exp2f(x)
#define log2f(x) xm_log2f(x)
#define sqrtf(x) xm_sqrtf(x)

#endif
