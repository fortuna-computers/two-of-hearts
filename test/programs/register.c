/* Registers the names that are its arguments, and returns the first error. If its own name is "stay" and
 * there was none, it sleeps until somebody ends it. */
#include "program.h"

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        Error e = process_register(argv[i]);

        if (e != OK)
            return e;
    }
    if (argv[0][0] == 's')
        for (;;)
            sleep_ms(FOREVER);
    return OK;
}
