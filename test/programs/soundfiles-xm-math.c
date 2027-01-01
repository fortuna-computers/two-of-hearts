/* The three functions of <math.h> that library/soundfiles/xm-config.h has for libxm, against what Python calculates:
 * test/kernel/soundfiles.c starts it. Returns 0, or the line of the first thing that wasn't as it should. */
#include "soundfiles-need.h"
#include "soundfiles-xm-math.h"
#include "soundfiles/xm-config.h"

#define MOST_WRONG 1e-5f
#define COUNT(table) (sizeof(table) / sizeof *(table))

static float number(uint32_t bits)
{
    float f;

    memcpy(&f, &bits, sizeof f);
    return f;
}

static bool near(float a, float b, float most)
{
    return a - b <= most && b - a <= most;
}

int main(void)
{
    for (size_t i = 0; i < COUNT(powers); i++) {
        float right = number(powers[i][1]);

        NEED(near(exp2f(number(powers[i][0])), right, right * MOST_WRONG));
    }
    for (size_t i = 0; i < COUNT(logarithms); i++)
        NEED(near(log2f(number(logarithms[i][0])), number(logarithms[i][1]), MOST_WRONG));
    for (size_t i = 0; i < COUNT(roots); i++)
        NEED(near(sqrtf(number(roots[i][0])), number(roots[i][1]), 1e-7f));
    NEED(exp2f(-1000.f) == 0.f && log2f(0.f) == -126.f && sqrtf(0.f) == 0.f);
    return 0;
}
