/* The `echo` of the tests, until the coreutils (11.8): its arguments in a line. */
#include <stdio.h>

int main(int count, char **args)
{
    for (int i = 1; i < count; i++)
        printf(i > 1 ? " %s" : "%s", args[i]);
    printf("\n");
    return fflush(stdout) != 0;
}
