/* Starts the program whose path is its second argument, with the arguments that follow, and with its
 * own env and folder. Returns the error. */
#include "program.h"

int main(int argc, char **argv)
{
    const ProcessStart *own = process_own();
    int number = -1;

    if (argc < 2)
        return -1;
    Error e = process_start(&(ProcessDescription){ .path = argv[1],
                                                   .args = (const char **)argv + 2,
                                                   .env = (const char **)own->env,
                                                   .folder = own->folder },
                            &number);
    if (e == OK ? number <= 0 || number == own->number : number != -1)
        return -2;
    return e;
}
