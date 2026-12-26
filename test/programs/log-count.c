/* Logs "count 0000", "count 0001" and so on, one each millisecond, until it is stopped. */
#include "program.h"

int main(void)
{
    char text[] = "count 0000";

    for (int i = 0;; i++) {
        for (int digit = 9, left = i; digit >= 6; digit--, left /= 10)
            text[digit] = (char)('0' + left % 10);
        log_text(text, sizeof text - 1);
        sleep_ms(1);
    }
}
