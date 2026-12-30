/* glibc 2.44 keeps the key that hides the addresses in a jmp_buf in a variable of its own.
 * ThreadSanitizer still reads it where it was before, in the thread's control block, finds zero,
 * and ends the program at the first siglongjmp. So the key is put there too. */
#include "pc.h"

#if defined __SANITIZE_THREAD__ && defined __x86_64__
#include <dlfcn.h>

static const uintptr_t *key; /* NULL with an older glibc, which needs nothing */

__attribute__((constructor))
static void find_key(void)
{
    key = dlvsym(RTLD_DEFAULT, "__pointer_chk_guard", "GLIBC_PRIVATE");
}

void before_siglongjmp(void)
{
    if (key)
        __asm__ volatile("mov %0, %%fs:0x30" : : "r"(*key));
}
#else
void before_siglongjmp(void)
{
}
#endif
