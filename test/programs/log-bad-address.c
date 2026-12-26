/* Gives the kernel an address that isn't the program's. */
#include "program.h"

int main(void)
{
    log_text((const char *)8, 5);
    LOG("still here");
    return 0;
}
