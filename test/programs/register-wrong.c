/* Registers a name that isn't in its memory. */
#include "program.h"

int main(void)
{
    return process_register((const char *)16);
}
