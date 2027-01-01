/* The types and constants that programs share with the kernel. Programs include it too, and it declares no
 * function, since those of the kernel's headers can't be called from a program. What each is for:
 * doc/internals/stream.md, block.md, database.md, resolver.md, process.md and screen.md */
#ifndef PROGRAM_TYPES_H
#define PROGRAM_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FOREVER UINT32_MAX /* a limit in ms that never passes */

/* ---- What is open ---- */

typedef struct Stream Stream;
typedef struct Block Block;

/* An open database or folder. Several threads can use it, and then share its changes. */
typedef struct Database Database;

/* The place in the values of a list, object or folder. Threads can share one: each value goes to one of
 * them. */
typedef struct Keys Keys;

/* Something that a program has open, of any type. */
typedef struct Handle Handle;

/* How something is opened. CREATE: a file, if missing. NEW: a file, and an error if there is
 * something. EMPTY: cut to size 0. END: always write there. The last four need WRITE, which can read
 * too. */
enum {
    OPEN_READ = 0,
    OPEN_WRITE = 1,
    OPEN_CREATE = 2,
    OPEN_NEW = 4,
    OPEN_EMPTY = 8,
    OPEN_END = 16,
};

#define NAME_SIZE 766 /* 255 characters in UTF-8, and the final zero */
#define SENDER_SIZE 64 /* who sent a message, with the final zero */

/* ---- Streams ---- */

typedef enum { FROM_START, FROM_HERE, FROM_END } MoveFrom;
typedef enum { WAIT_READ, WAIT_WRITE } WaitFor;

/* ---- Blocks ---- */

#define AT_END UINT64_MAX /* a position for block_write */

/* ---- Databases ---- */

typedef enum { DB_NULL, DB_BOOL, DB_INT, DB_DECIMAL, DB_TEXT, DB_LIST, DB_OBJECT } DbType;

typedef struct {
    DbType type;
    bool boolean;
    int64_t integer;
    double decimal;
    char *text; /* memory of who asks. With text_size 0 it isn't written */
    size_t text_size;
} DbValue;

/* ---- The screen ---- */

/* A character of the text mode, as in /dev/screen/text. The numbers of the 16 colors are the ANSI ones: 0 black,
 * 1 dark red, ... 15 white. */
typedef struct {
    uint16_t character; /* Unicode */
    uint8_t ink, paper; /* 0 to 15; the other bits must be 0 */
} TextCell;

#endif
