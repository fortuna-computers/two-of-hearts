/* Characters to the bytes of UTF-8 and back. Nothing here allocates memory, so that it also works
 * after a crash. Full description: doc/internals/utilities.md */
#ifndef UTILITIES_UTF8_H
#define UTILITIES_UTF8_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UTF8_INVALID UINT32_MAX

/* The size of the character that begins with this byte, or 0 if none does. */
size_t utf8_size(unsigned char first);

/* Reads the first character of text, whose size isn't 0, and returns its bytes. An invalid one is
 * UTF8_INVALID, of one byte. */
size_t utf8_decode(const char *text, size_t size, uint32_t *character);

/* At most 4 bytes, without a final zero. Returns how many. */
size_t utf8_encode(uint32_t character, char *out);

/* Where the characters beside this position begin. */
size_t utf8_next(const char *text, size_t size, size_t at);
size_t utf8_previous(const char *text, size_t at);

/* Is all of it UTF-8? */
bool utf8_valid(const char *text, size_t size);

#endif
