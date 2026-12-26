/* The checks of make test-memory: there, GCC makes programs call these before each access to
 * memory. Nothing calls them in an ordinary build.
 *
 * They run as part of the program, on its stack, and a stop may interrupt them anywhere: no locks,
 * no memory allocation, no log. */
#include "pc.h"

/* Never mapped, so that the access itself crashes, as in an ordinary build. */
#define NOWHERE_END 4096

static inline void check_access(const volatile void *p, size_t size, bool write, void *caller)
{
    ProgramState *program = &thread_self()->program;
    char *volatile nowhere = NULL;

    if (!atomic_load(&program->in_program)) /* the loader runs a program's constructors */
        return;
    if ((uintptr_t)p < NOWHERE_END || code_owns_memory((const void *)p, size, write))
        return;
    program->fault = (Fault){
        .address = (uintptr_t)p,
        .instruction = (uintptr_t)caller - 1, /* inside the call, which is in the line to show */
        .access = write ? ACCESS_WRITE : ACCESS_READ,
        .refused = true,
    };
    /* A real fault goes on from here on the stack for faults, since this one may be nearly full,
     * and stops gdb. Not a trap, which gdb wouldn't pass on. */
    *nowhere = 0;
}

/* GCC's names. */
#define CHECKS(size)                                                          \
    void __asan_load##size##_noabort(void *p);                                \
    void __asan_store##size##_noabort(void *p);                               \
    void __asan_load##size##_noabort(void *p)                                 \
    {                                                                         \
        check_access(p, size, false, __builtin_return_address(0));            \
    }                                                                         \
    void __asan_store##size##_noabort(void *p)                                \
    {                                                                         \
        check_access(p, size, true, __builtin_return_address(0));             \
    }

CHECKS(1)
CHECKS(2)
CHECKS(4)
CHECKS(8)
CHECKS(16)

void __asan_loadN_noabort(void *p, ptrdiff_t size);
void __asan_storeN_noabort(void *p, ptrdiff_t size);
void __asan_handle_no_return(void);

void __asan_loadN_noabort(void *p, ptrdiff_t size)
{
    check_access(p, (size_t)size, false, __builtin_return_address(0));
}

void __asan_storeN_noabort(void *p, ptrdiff_t size)
{
    check_access(p, (size_t)size, true, __builtin_return_address(0));
}

/* Called before a function that doesn't return. */
void __asan_handle_no_return(void)
{
}
