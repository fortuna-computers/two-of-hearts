/* Where errno is. Until 8.2.2 all the threads of a program share it. */
#include <errno.h>

#include "features.h"

int *__errno_location(void)
{
    static int number;

    return &number;
}

weak_alias(__errno_location, ___errno_location);
