/* For the tests of kshell's commands: runs a line and compares what it prints. */
#ifndef OUTPUT_H
#define OUTPUT_H

#include "internal.h"
#include "test.h"

/* What the last line printed, with its colors. */
static OutputText last_output;

/* The test build has a part more than the tests make, pc-link. Takes its line out of the text. */
static inline void remove_link_line(char *text)
{
    static const char name[] = "pc-link ";
    char *line = text;

    while (line && strncmp(line, name, strlen(name)) != 0) {
        line = strchr(line, '\n');
        line = line ? line + 1 : NULL;
    }
    char *end = line ? strchr(line, '\n') : NULL;
    if (end)
        memmove(line, end + 1, strlen(end + 1) + 1);
}

#define COMPARED_SIZE 8192

/* In the text, a line that is all in red begins with "!", which isn't printed. Without a part in
 * red anywhere else. */
static inline void run_and_compare(const char *command, const char *wanted, int line)
{
    static char *text; /* not an array: the Nano's internal memory has no room for it */
    size_t size = 0;
    bool red = false;

    if (!text)
        text = mem_alloc(COMPARED_SIZE);
    if (!text) {
        test_check(false, __FILE__, line, "memory for the output");
        return;
    }
    output_clear();
    command_run(kshell_commands, command);
    output_finish();
    last_output = output_text();
    for (size_t i = 0; i < last_output.size && size < COMPARED_SIZE - 2; i++) {
        char c = last_output.text[i];

        if (is_color_mark(c)) {
            red = c == COLOR_MARK + COLOR_ERROR;
            continue;
        }
        if (red && (size == 0 || text[size - 1] == '\n'))
            text[size++] = '!';
        text[size++] = c;
    }
    text[size] = '\0';
    remove_link_line(text);
    if (!wanted || strcmp(text, wanted) == 0)
        return;
    test_check(false, __FILE__, line, command);
    test_print("wanted:\n");
    test_print(wanted);
    test_print("got:\n");
    test_print(text);
}

#define PRINTS(command, wanted) run_and_compare(command, wanted, __LINE__)

/* Does this text begin at from, whatever colors it has? Returns where it ends, or NULL. */
static inline const char *after_text(const char *from, const char *wanted)
{
    const char *end = last_output.text + last_output.size;

    for (; *wanted; from++) {
        if (from >= end)
            return NULL;
        if (is_color_mark(*from))
            continue;
        if (*from != *wanted++)
            return NULL;
    }
    return from;
}

/* Is this somewhere in the text of what the last line printed, in whatever colors? */
static inline bool printed(const char *wanted)
{
    for (size_t i = 0; i < last_output.size; i++)
        if (after_text(last_output.text + i, wanted))
            return true;
    return false;
}

/* The color of the first place where this text is in what the last line printed, or -1. The text
 * must be all in one color. */
static inline int color_of(const char *wanted)
{
    size_t size = strlen(wanted);
    int color = COLOR_NORMAL;

    for (size_t i = 0; i + size <= last_output.size; i++) {
        if (is_color_mark(last_output.text[i]))
            color = last_output.text[i] - COLOR_MARK;
        else if (memcmp(last_output.text + i, wanted, size) == 0)
            return color;
    }
    return -1;
}

#define COLOR_OF(wanted) color_of(wanted)

/* The color in which the line ends that first has this text, or -1. */
static inline int color_at_line_end(const char *wanted)
{
    size_t size = strlen(wanted), at = 0;

    while (at + size <= last_output.size && memcmp(last_output.text + at, wanted, size) != 0)
        at++;
    if (at + size > last_output.size)
        return -1;
    while (at < last_output.size && last_output.text[at] != '\n')
        at++;
    while (at > 0 && !is_color_mark(last_output.text[at - 1]))
        at--;
    return at ? last_output.text[at - 1] - COLOR_MARK : COLOR_NORMAL;
}

#endif
