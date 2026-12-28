#include <stdlib.h>

#include "log.h"
#include "test.h"

void test_print(const char *text)
{
    log_write_text(text, strlen(text));
}

_Noreturn void test_exit(bool ok)
{
    log_drain();
    exit(ok ? 0 : 1);
}
