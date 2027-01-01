/* What the tests of soundfiles.1 share: saying what failed, and building WAV files in memory. */
#ifndef SOUNDFILES_H
#define SOUNDFILES_H

#include <stdlib.h>
#include <string.h>

#include "program.h"
#include "res2h/res2h.h"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

/* As NEED, in a function that returns the line of another's failure. */
#define PASS(call)          \
    do {                    \
        int line = (call);  \
                            \
        if (line)           \
            return line;    \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

typedef struct {
    uint8_t *p;
    size_t n;
} Blob;

static void put(Blob *b, const void *data, size_t n)
{
    b->p = realloc(b->p, b->n + n);
    memcpy(b->p + b->n, data, n);
    b->n += n;
}

static inline void put16(Blob *b, unsigned value)
{
    const uint8_t bytes[2] = { (uint8_t)value, (uint8_t)(value >> 8) };

    put(b, bytes, 2);
}

static inline void put32(Blob *b, uint32_t value)
{
    put16(b, value & 0xffff);
    put16(b, value >> 16);
}

typedef struct {
    unsigned tag, channels, rate, bits, align;
    int extensible;
} Format;

static inline Format pcm(unsigned channels, unsigned bits, unsigned rate)
{
    return (Format){ 1, channels, rate, bits, channels * (bits / 8), 0 };
}

static inline void put_format(Blob *b, Format f)
{
    put(b, "fmt ", 4);
    put32(b, f.extensible ? 40 : 16);
    put16(b, f.extensible ? 0xfffe : f.tag);
    put16(b, f.channels);
    put32(b, f.rate);
    put32(b, f.rate * f.align);
    put16(b, f.align);
    put16(b, f.bits);
    if (f.extensible) {
        put16(b, 22);
        put16(b, f.bits);
        put32(b, 3);
        put16(b, f.tag);
        put(b, "\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71", 14);
    }
}

static inline Blob riff(void)
{
    Blob b = { 0 };

    put(&b, "RIFF", 4);
    put32(&b, 0);
    put(&b, "WAVE", 4);
    return b;
}

/* RIFF, "fmt " and "data", with `size` as the size of the second, and `n` bytes of it. */
static inline Blob make(Format f, const void *data, size_t n, uint32_t size)
{
    Blob b = riff();

    put_format(&b, f);
    put(&b, "data", 4);
    put32(&b, size);
    put(&b, data, n);
    return b;
}

/* A new file with this content. */
static inline Error put_file(const char *path, const void *content, size_t size)
{
    Block *b;
    Error e = res2h_block_open(path, OPEN_WRITE | OPEN_CREATE | OPEN_EMPTY, &b);

    if (e != OK)
        return e;
    e = res2h_block_write(b, 0, content, size, NULL);
    Error closed = res2h_block_close(b);
    return e != OK ? e : closed;
}

#endif
