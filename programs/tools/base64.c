/* base64: any bytes as text, and back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "common.h"
#include "res2h/res2h.h"

const char tool_name[] = "base64", tool_usage[] = "base64 [-d] [-w COLUMNS] [FILE]";

#define PIECE 4096

static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

typedef struct {
    Stream *stream;
    const char *name;
    bool failed; /* and that was said */
    size_t size, at;
    unsigned char bytes[PIECE];
} Input;

/* -1: no more. */
static int next_byte(Input *in)
{
    if (in->at == in->size) {
        Error e = res2h_stream_read(in->stream, in->bytes, sizeof in->bytes, &in->size, FOREVER);

        in->at = 0;
        if (e != OK) {
            in->size = 0;
            if (e != ERROR_STREAM_END) {
                fail(in->name, e);
                in->failed = true;
            }
            return -1;
        }
        if (in->size == 0) /* an empty message */
            return next_byte(in);
    }
    return in->bytes[in->at++];
}

/* ---- To text ---- */

static void write_digit(char digit, long columns, long *column)
{
    putchar(digit);
    if (++*column == columns) {
        putchar('\n');
        *column = 0;
    }
}

/* columns 0: all in one line, without an end. */
static void encode(Input *in, long columns)
{
    long column = 0;
    int byte = 0;

    while (byte >= 0 && !ferror(stdout)) {
        uint32_t group = 0;
        int count = 0;

        while (count < 3 && (byte = next_byte(in)) >= 0)
            group |= (uint32_t)byte << (16 - 8 * count++);
        if (count == 0 || in->failed)
            break;
        for (int i = 0; i < 4; i++)
            write_digit(i <= count ? digits[group >> (18 - 6 * i) & 63] : '=', columns, &column);
    }
    if (columns > 0 && column > 0)
        putchar('\n');
}

/* ---- And back ---- */

/* The value of each digit, from 1; 0: it isn't one. */
static void make_values(unsigned char values[256])
{
    memset(values, 0, 256);
    for (int i = 0; i < 64; i++)
        values[(unsigned char)digits[i]] = (unsigned char)(i + 1);
}

/* Four digits are three bytes. At the end, "xx==" is one and "xxx=" two. */
static void decode(Input *in)
{
    unsigned char values[256];
    unsigned long long position = 0;
    uint32_t group = 0;
    int count = 0, padding = 0, byte;

    make_values(values);
    while ((byte = next_byte(in)) >= 0 && !ferror(stdout)) {
        position++;
        if (byte == '\n' || byte == '\r')
            continue;
        if (byte == '=' && count + padding >= 2 && count + padding < 4) {
            padding++;
            continue;
        }
        if (!values[byte] || padding > 0) {
            char why[64];

            snprintf(why, sizeof why, "not base64, at byte %llu", position);
            fail_because(in->name, why);
            in->failed = true;
            break;
        }
        group = group << 6 | (uint32_t)(values[byte] - 1);
        if (++count == 4) {
            for (int shift = 16; shift >= 0; shift -= 8)
                putchar((int)(group >> shift & 255));
            group = 0;
            count = 0;
        }
    }
    if (in->failed)
        return;
    if (byte < 0 && count > 0 && count + padding != 4) {
        fail_because(in->name, "not base64: it ends too early");
        in->failed = true;
        return;
    }
    if (count >= 2)
        putchar((int)(group >> (6 * count - 8) & 255));
    if (count == 3)
        putchar((int)(group >> 2 & 255));
}

/* ---- The command line ---- */

static bool open_input(const char *name, Input *in)
{
    char full[PATH_SIZE];

    in->name = name;
    if (strcmp(name, "-") == 0) {
        in->name = "the input";
        in->stream = b2h_program_input();
        return true;
    }
    if (!full_path(name, full))
        return false;

    Error e = res2h_stream_open(full, OPEN_READ, &in->stream, FOREVER);

    if (e != OK)
        fail(name, e);
    return e == OK;
}

int main(int count, char **args)
{
    static Input in;
    static char buffer[PIECE];
    bool decoding = false;
    long columns = 76;
    int i = 1;

    for (; i < count && args[i][0] == '-' && args[i][1]; i++) {
        if (strcmp(args[i], "--") == 0) {
            i++;
            break;
        }
        if (strcmp(args[i], "-d") == 0) {
            decoding = true;
        } else if (strncmp(args[i], "-w", 2) == 0) {
            const char *number = args[i][2] ? args[i] + 2 : ++i < count ? args[i] : "";
            size_t length = strlen(number);

            if (length == 0 || length > 9 || number[strspn(number, "0123456789")])
                return show_usage();
            columns = atol(number);
        } else {
            return show_usage();
        }
    }
    if (count - i > 1)
        return show_usage();
    if (!open_input(i < count ? args[i] : "-", &in))
        return RESULT_FAILED;
    setvbuf(stdout, buffer, _IOFBF, sizeof buffer); /* in a pipe, otherwise each line goes alone */
    if (decoding)
        decode(&in);
    else
        encode(&in, columns);
    return finish(in.failed ? RESULT_FAILED : 0);
}
