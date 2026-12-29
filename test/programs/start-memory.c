/* Logs its ProcessStart, writes over the texts, and returns the sum of all it got: its number, how
 * many arguments, and each byte of the texts. -1: something was wrong. */
#include "program.h"

static size_t length(const char *text)
{
    size_t n = 0;

    while (text[n])
        n++;
    return n;
}

/* The start of the text, if it is long. */
static void log_with(const char *title, const char *text)
{
    char line[100];
    size_t n = 0;

    while (*title)
        line[n++] = *title++;
    while (*text && n < sizeof line)
        line[n++] = *text++;
    log_text(line, n);
}

static int sum(const char *text)
{
    int total = 0;

    for (; *text; text++)
        total += (unsigned char)*text;
    return total;
}

static int sum_list(const char *title, char **list)
{
    int total = 0;

    for (int i = 0; list[i]; i++) {
        if (i < 5)
            log_with(title, list[i]);
        total += sum(list[i]);
    }
    return total;
}

/* False if the texts of the list don't keep what is written there. */
static int write_over(char **list)
{
    for (int i = 0; list[i]; i++) {
        size_t size = length(list[i]);

        for (size_t j = 0; j < size; j++)
            list[i][j] = 'x';
        if (sum(list[i]) != (int)size * 'x')
            return 0;
    }
    return 1;
}

int main(int argc, char **argv)
{
    const ProcessStart *own = process_own();

    sleep_ms(20); /* others start meanwhile, and the kernel frees its copy */
    if (argc != own->arg_count || argv != own->args || argv[argc])
        return -1;
    int total = own->number + argc + sum_list("argument ", argv) + sum_list("env ", own->env) +
                sum(own->folder);
    log_with("folder ", own->folder);
    return write_over(argv) && write_over(own->env) ? total : -1;
}
