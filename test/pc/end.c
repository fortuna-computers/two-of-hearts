#include <stdlib.h>

#include "test.h"

void test_print(const char *text)
{
    console_write(text, strlen(text));
}

_Noreturn void test_exit(bool ok)
{
    exit(ok ? 0 : 1);
}
