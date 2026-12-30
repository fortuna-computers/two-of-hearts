/* What vfork.c starts. Writes its arguments, its folder and the labels that it finds, one per line, to
 * "output", and returns its first argument as a number; 100 if it has no "output". */
#include "resources.h"

static Stream *output;

static void write_line(const char *text)
{
    size_t size = 0;

    while (text[size])
        size++;
    if (stream_write(output, text, size, NULL, FOREVER) != OK ||
        stream_write(output, "\n", 1, NULL, FOREVER) != OK)
        program_exit(101);
}

int main(int argc, char **argv)
{
    static const char *const labels[] = { "input", "output", "error", "3" };
    int result = 0;
    Stream *stream;

    if (get_inherited_stream("output", &output) != OK)
        return 100;
    for (int i = 0; i < argc; i++)
        write_line(argv[i]);
    write_line(process_own()->folder);
    for (size_t i = 0; i < sizeof labels / sizeof labels[0]; i++)
        if (get_inherited_stream(labels[i], &stream) == OK)
            write_line(labels[i]);
    for (const char *digit = argc > 1 ? argv[1] : ""; *digit; digit++)
        result = result * 10 + *digit - '0';
    return result;
}
