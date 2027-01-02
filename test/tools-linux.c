/* Linked into each tool that the PC's Linux runs (test/user/tools.py). Here text is always UTF-8, as in musl; in glibc only
 * after setlocale, which sbase never calls. */
#include <locale.h>

__attribute__((constructor)) static void use_utf8(void)
{
    setlocale(LC_ALL, "C.UTF-8");
}
