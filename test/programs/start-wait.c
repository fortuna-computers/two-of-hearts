/* Starts the program whose path is its second argument, says so, and waits. */
#include "program.h"

int main(int argc, char **argv)
{
    int number;

    if (argc < 2)
        return -1;
    Error e = process_start(&(ProcessDescription){ .path = argv[1],
                                                   .args = (const char **)argv + 1 }, &number);
    if (e != OK)
        return e;
    LOG("started");
    sleep_ms(FOREVER);
    return -2;
}
