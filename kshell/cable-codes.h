/* The codes of a terminal, without the cable itself: its bytes to keys, and what it can show. The program `shell` is
 * built with it too. */
#ifndef KSHELL_CABLE_CODES_H
#define KSHELL_CABLE_CODES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "key.h"

/* Turns the bytes of a terminal into keys. All zeros at the start. */
typedef struct {
    enum { CABLE_TEXT, CABLE_ESCAPE, CABLE_CODE, CABLE_CODE_O } state;
    unsigned numbers[2]; /* of the code: ESC [ 24 ; 80 R */
    unsigned number;     /* which of them is being read; more are ignored */
    char partial[4];     /* the beginning of a character */
    size_t partial_size;
    unsigned rows, columns; /* the last size that the terminal told, or 0 */
} CableParser;

/* True if this byte completed a key. */
bool cable_parse(CableParser *p, unsigned char byte, KshellKey *key);

/* After a while without bytes: true if there was an ESC alone. */
bool cable_parse_silence(CableParser *p, KshellKey *key);

/* One character, one column: false for control characters, and for those that a terminal shows in
 * two columns or in none. */
bool cable_can_show(uint32_t character);

#endif
