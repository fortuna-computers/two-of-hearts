/* The /bin/sh of the tests, until the real one (11.7): only -c, with "exit N", "echo WORDS" or "cat". */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int count, char **args)
{
    const char *command = count == 3 && strcmp(args[1], "-c") == 0 ? args[2] : "";
    char piece[512];
    ssize_t got;

    if (strncmp(command, "exit ", 5) == 0)
        return atoi(command + 5);
    if (strncmp(command, "echo ", 5) == 0) {
        const size_t size = strlen(command + 5);

        return write(1, command + 5, size) != (ssize_t)size || write(1, "\n", 1) != 1;
    }
    if (strcmp(command, "cat") == 0) {
        while ((got = read(0, piece, sizeof piece)) > 0)
            if (write(1, piece, (size_t)got) != got)
                return 1;
        return 0;
    }
    return count == 1 ? 0 : 2; /* alone it has nothing to do, as when the tests are built */
}
