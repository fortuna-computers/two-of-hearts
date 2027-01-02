/* The `cat` of the tests, until the coreutils (11.8): its input, or only the first SIZE bytes of it. cat [SIZE] */
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

int main(int count, char **args)
{
    static char piece[16384];
    size_t left = count > 1 ? strtoul(args[1], NULL, 10) : SIZE_MAX;
    ssize_t got = 1;

    while (left > 0 && (got = read(0, piece, left < sizeof piece ? left : sizeof piece)) > 0) {
        if (write(1, piece, (size_t)got) != got)
            return 1;
        left -= (size_t)got;
    }
    return got < 0;
}
