/* Logs 50 different lines: "line 00" to "line 49". */
#include "program.h"

int main(void)
{
    char text[] = "line 00";

    for (int i = 0; i < 50; i++) {
        text[5] = (char)('0' + i / 10);
        text[6] = (char)('0' + i % 10);
        log_text(text, sizeof text - 1);
    }
    return 0;
}
