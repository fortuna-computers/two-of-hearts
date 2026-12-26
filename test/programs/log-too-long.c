/* Gives the kernel a text that would go past the program's memory. */
#include "program.h"

static char text[] = "text";

int main(void)
{
    log_text(text, 100000000);
    LOG("still here");
    return 0;
}
