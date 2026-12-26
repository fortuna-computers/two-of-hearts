/* The example: make run PROGRAM=hello */
#include "program.h"

int main(void)
{
    LOG("Hello from a program");
    sleep_ms(500);
    LOG("Goodbye");
    return 0;
}
