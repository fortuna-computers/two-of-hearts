/* Asks the kernel whose memory some addresses are: address, size, to write. Returns the number of
 * the first wrong answer, or 0. */
#include "program.h"

extern char _end[]; /* the linker's: the end of the variables */

static int number = 5;                                /* with a value in the file */
static _Alignas(16) char zeros[100000];               /* without one */
static const char text[] = "constant";
static const char *const texts[] = { text, "other" }; /* filled in by the loader, then read-only */

static int asks;

/* The first wrong answer, or 0. */
static int wrong;

static void expect(int answer, const volatile void *p, unsigned long size, int write)
{
    asks++;
    if (kernel_call(1, (long)p, (long)size, write, 0, 0, 0) != answer && wrong == 0)
        wrong = asks;
}

int main(void)
{
    volatile int local = 0;

    expect(1, &number, sizeof number, 0);           /* 1 */
    expect(1, &number, sizeof number, 1);
    expect(1, zeros, sizeof zeros, 0);
    expect(1, zeros, sizeof zeros, 1);
    expect(1, text, sizeof text, 0);                /* 5 */
    expect(0, text, sizeof text, 1);
    expect(1, texts, sizeof texts, 0);
    expect(0, texts, sizeof texts, 1);
    expect(1, (const void *)main, 4, 0);
    expect(0, (const void *)main, 4, 1);            /* 10 */
    expect(1, &local, sizeof local, 0);
    expect(1, &local, sizeof local, 1);
    expect(1, _end - 16, 1, 1);
    expect(0, _end, 1, 0);
    expect(0, _end - 16, 17, 0);                    /* 15 */
    expect(0, zeros, -1UL, 0);
    expect(0, zeros, -(unsigned long)zeros, 0);
    expect(0, zeros, -(unsigned long)zeros + 1, 0);
    expect(0, &local, -1UL, 0);
    expect(0, 0, 1, 0);                             /* 20 */
    expect(0, (const void *)8, 1, 1);
    expect(0, (const void *)-1L, 1, 0);
    expect(1, 0, 0, 1);
    expect(1, (const void *)-1L, 0, 0);
    return wrong;
}
