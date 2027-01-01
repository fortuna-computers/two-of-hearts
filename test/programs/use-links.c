/* Checks its three libraries, and then does what the letter of the second argument says. */
#include "../libraries/links.h"
#include "program.h"

#define NEED(condition)      \
    do {                     \
        if (!(condition))    \
            return __LINE__; \
    } while (0)

/* 0, or the line of the first thing that wasn't as it should. */
static int check(void)
{
    NEED(base_next() == 1 && links_next() == 2 && again_next() == 3); /* one base.1 for all */
    NEED(links_entry == 2 && again_entry == 3 && base_add_entry() == 4);
    NEED(again_number == process_own()->number);
    return 0;
}

int main(int argc, char **argv)
{
    int line = check(), number;
    const char *path = argc > 2 ? argv[2] : "", *letter = argc > 3 ? argv[3] : "";
    const char *args[] = { "use-links", letter, NULL };
    const ProcessDescription other = { .path = path, .args = args };

    if (line != 0 || argc < 2)
        return line;
    switch (argv[1][0]) {
    case 'c': /* only the check, which the log tells too */
        LOG("checked");
        return 0;
    case 'w':
        LOG("waiting");
        sleep_ms(FOREVER);
        break;
    case 's': /* starts the program of the third argument, with the letter of the fourth, and returns the error */
        return process_start(&other, &number);
    case 'r': /* turns into it, or returns the error */
        return process_replace(&other);
    }
    return __LINE__;
}
