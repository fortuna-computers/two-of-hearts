#include <stdlib.h>

#include "test.h"

_Noreturn void test_exit(bool ok)
{
    exit(ok ? 0 : 1);
}
