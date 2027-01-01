/* The part of C23's <stdbit.h> that libxm uses: musl 1.2.5 has none. By hand, since GCC's own way is a call to a
 * function that no library of ours promises. */
#ifndef XM_COMPAT_STDBIT_H
#define XM_COMPAT_STDBIT_H

static inline unsigned stdc_count_ones(unsigned long long x)
{
    unsigned count = 0;

    for (; x; x &= x - 1) /* takes the lowest one away */
        count++;
    return count;
}

#endif
