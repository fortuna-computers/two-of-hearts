/* Linked only into the programs that use it. It never goes into a library. */
#include "say.h"

#include <stdarg.h>
#include <string.h>

#include "res2h/res2h.h"

typedef struct {
    Stream *output;
    size_t size;
    char text[128];
} Line;

static void send(Line *line)
{
    if (line->size > 0)
        res2h_stream_write(line->output, line->text, line->size, NULL, FOREVER);
    line->size = 0;
}

static void add(Line *line, const char *text, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        if (line->size == sizeof line->text)
            send(line);
        line->text[line->size++] = text[i];
    }
}

static void add_number(Line *line, int number)
{
    char digits[12];
    size_t at = sizeof digits;
    unsigned rest = number < 0 ? 0u - (unsigned)number : (unsigned)number;

    do {
        digits[--at] = (char)('0' + rest % 10);
        rest /= 10;
    } while (rest > 0);
    if (number < 0)
        digits[--at] = '-';
    add(line, digits + at, sizeof digits - at);
}

void say(const char *format, ...)
{
    static Stream *output;
    va_list values;

    if (!output && res2h_get_inherited_stream("output", &output) != OK)
        return;
    Line line = { .output = output };
    va_start(values, format);
    while (*format) {
        size_t plain = strcspn(format, "%");

        add(&line, format, plain);
        format += plain;
        if (!*format)
            break;
        if (format[1] == 'd') {
            add_number(&line, va_arg(values, int));
        } else if (format[1] == 's') {
            const char *text = va_arg(values, const char *);

            add(&line, text, strlen(text));
        } else if (format[1] == '%') {
            add(&line, "%", 1);
        } else {
            add(&line, "%", 1);
            format++;
            continue;
        }
        format += 2;
    }
    va_end(values);
    send(&line);
}
