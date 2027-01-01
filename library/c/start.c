/* Linked into every program that uses the C library: where it starts, and its mark. It has its own way into the
 * kernel, since those of the libraries are hidden in them. */
#include <stdlib.h>

#include "gate.h"

int main(); /* without its parameters: a program has none, two or three */

static Gate *gate;
static const ProcessStart *own;

/* The loader puts here the list of the first functions of its libraries, which ends with NULL. */
typedef int LibraryEntry(Gate *, const void *start);
__attribute__((visibility("default"))) LibraryEntry *const *library_entries;

__attribute__((visibility("default"))) int program_entry(Gate *kernel_gate, const void *start)
{
    gate = kernel_gate;
    own = start;
    for (LibraryEntry *const *entry = library_entries; entry && *entry; entry++)
        (*entry)(kernel_gate, start);
    exit(main(own->arg_count, own->args, own->env));
}

long kernel_call(long number, long a, long b, long c, long d, long e, long f)
{
    return gate(number, a, b, c, d, e, f);
}

const ProcessStart *process_own(void)
{
    return own;
}

/* An ELF note without content, by which the loader knows our programs. Libraries have another type
 * (library/shared/mark.c). */
__attribute__((section(".note.TwoOfHearts"), used, aligned(4))) static const struct {
    unsigned name_size, content_size, type;
    char name[12];
} mark = { sizeof mark.name, 0, 1, "TwoOfHearts" };
