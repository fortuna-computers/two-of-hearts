/* What strtol asks for when its text ends, which never happens: musl shares its code with scanf, which reads files. */
#include <stdio.h>

int __uflow(FILE *);

int __uflow(FILE *file)
{
    (void)file;
    return EOF;
}
