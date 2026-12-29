/* Checks the bytes that code_run gave it: byte i must be the low 8 bits of 7 * i + 1. It asks the
 * kernel for their size (call 1, with their address) and for how much stack to use (call 2), fills
 * that much, makes call 3, and looks again. Returns 0, or what was wrong.
 *
 * They aren't a ProcessStart, so start.c must not read them: it has its own program_entry. */
#include "program.h"

static int bytes_right(const volatile unsigned char *bytes, long size)
{
    for (long i = 0; i < size; i++)
        if (bytes[i] != (unsigned char)(7 * i + 1))
            return 0;
    return 1;
}

__attribute__((visibility("default"))) int program_entry(Gate *gate, const void *start)
{
    long size = gate(1, (long)start, 0, 0, 0, 0, 0);

    if (!bytes_right(start, size))
        return 1;
    long stack = gate(2, 0, 0, 0, 0, 0, 0);
    volatile unsigned char *used = __builtin_alloca((size_t)stack);
    for (long i = stack; i-- > 0;)
        used[i] = 0x5a;
    gate(3, 0, 0, 0, 0, 0, 0);
    if (!bytes_right(start, size))
        return 2;
    for (long i = 0; i < stack; i++)
        if (used[i] != 0x5a)
            return 3;
    return 0;
}

/* start.c calls it, in the program_entry that isn't used. */
int main(void)
{
    return -1;
}
