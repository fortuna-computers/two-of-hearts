/* Linked into every program: where it starts, its way into the kernel, and its mark. */
#include <stddef.h>

#include "introspection.h"
#include "program.h"

typedef long Gate(long number, long a, long b, long c, long d, long e, long f);

int main(void);

static Gate *gate;

__attribute__((visibility("default"))) int program_entry(Gate *kernel_gate)
{
    gate = kernel_gate;
    return main();
}

long kernel_call(long number, long a, long b, long c, long d, long e, long f)
{
    return gate(number, a, b, c, d, e, f);
}

Error introspect(uint32_t version, uint32_t operation, const void *request, size_t request_size,
                 void *answer, size_t answer_size)
{
    return (Error)kernel_call(CALL_INTROSPECT, (long)version, (long)operation, (long)request,
                              (long)request_size, (long)answer, (long)answer_size);
}

/* An ELF note without content, by which the loader knows our programs. */
__attribute__((section(".note.TwoOfHearts"), used, aligned(4))) static const struct {
    unsigned name_size, content_size, type;
    char name[12];
} mark = { sizeof mark.name, 0, 1, "TwoOfHearts" };

/* GCC calls these four by itself. */

void *memcpy(void *restrict to, const void *restrict from, size_t size)
{
    char *t = to;
    const char *f = from;

    while (size-- > 0)
        *t++ = *f++;
    return to;
}

void *memmove(void *to, const void *from, size_t size)
{
    char *t = to;
    const char *f = from;

    if (t < f)
        return memcpy(to, from, size);
    while (size-- > 0)
        t[size] = f[size];
    return to;
}

void *memset(void *to, int value, size_t size)
{
    char *t = to;

    while (size-- > 0)
        *t++ = (char)value;
    return to;
}

int memcmp(const void *a, const void *b, size_t size)
{
    const unsigned char *x = a, *y = b;

    for (; size > 0; size--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}
