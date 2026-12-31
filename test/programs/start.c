/* Linked into every program: where it starts, its way into the kernel, and its mark. */
#include <stddef.h>

#include "introspection.h"
#include "program.h"

int main(); /* without its parameters: most programs have none */

static Gate *gate;
static const ProcessStart *own;

/* The loader puts here the list of the first functions of its libraries, which ends with NULL. NULL: it has no
 * libraries. */
typedef int LibraryEntry(Gate *, const void *start);
__attribute__((visibility("default"))) LibraryEntry *const *library_entries;

/* start is NULL only in the tests of code_run. Weak: start-bytes.c has its own. */
__attribute__((visibility("default"), weak)) int program_entry(Gate *kernel_gate, const void *start)
{
    gate = kernel_gate;
    own = start;
    for (LibraryEntry *const *entry = library_entries; entry && *entry; entry++)
        (*entry)(kernel_gate, start);
    return own ? main(own->arg_count, own->args) : main(0, (char **)NULL);
}

const ProcessStart *process_own(void)
{
    return own;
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

/* An ELF note without content, by which the loader knows our programs. Libraries have another type (test/libraries/mark.c). */
__attribute__((section(".note.TwoOfHearts"), used, aligned(4))) static const struct {
    unsigned name_size, content_size, type;
    char name[12];
} mark = { sizeof mark.name, 0, 1, "TwoOfHearts" };
