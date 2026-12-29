/* Starts the program whose path is its second argument five times. Returns the first error. */
#include "program.h"

int main(int argc, char **argv)
{
    int last = 0;

    if (argc < 2)
        return -1;
    for (int i = 0; i < 5; i++) {
        int number = 0;
        Error e = process_start(&(ProcessDescription){ .path = argv[1],
                                                       .args = (const char **)argv + 1 }, &number);
        if (e != OK)
            return e;
        if (number <= last)
            return -2;
        last = number;
    }
    return 0;
}
