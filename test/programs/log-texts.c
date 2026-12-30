/* Logs texts of every kind that is allowed. */
#include "program.h"

static char xs[257];

int main(void)
{
    LOG("constant");
    LOG("");
    log_text((const char *)8, 0);
    LOG("two\nlines");
    LOG("\n\n");
    LOG("a\0zero");
    for (size_t i = 0; i < sizeof xs; i++)
        xs[i] = 'x';
    log_text(xs, 256);
    log_text(xs, 257);
    log_text(xs, 200);
    LOG("end");
    return 0;
}
