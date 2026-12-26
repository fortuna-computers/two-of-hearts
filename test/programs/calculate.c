/* Gives the kernel the same calculation again and again, with integers and floating point. The
 * answer of each call is the length of the next one; 0 ends the program. */
#include "program.h"

int main(void)
{
    int rounds = 0;
    long length = 1;

    while (length > 0) {
        unsigned sum = 1;
        double fraction = 1;

        for (long i = 0; i < length; i++) {
            sum = sum * 1103515245 + 12345;
            fraction = fraction / 2 + 1;
        }
        length = kernel_call(rounds++, length, sum, (long)(fraction * 1000000), 0, 0, 0);
    }
    return rounds;
}
