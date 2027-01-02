/* See notice.h. */
#include "notice.h"

#include <string.h>

#include "res2h/res2h.h"

#define FIRST_KEYBOARD "/dev/bluetooth/first_keyboard"
#define TEXT_SIZE 160 /* as the kernel makes it */
#define STATE_SIZE 16
/* On the Nano the radio comes some 2 s after the start, and nothing tells of it. */
#define TRY_EVERY_US 1000000
#define TRY_FOR_US 30000000

static Database *first; /* NULL: not found yet, or over */
static Stream *changes;
static int64_t next_try, last_try; /* 0: no more */
static char text[TEXT_SIZE];

static void stop_following(void)
{
    if (changes)
        res2h_stream_close(changes);
    if (first)
        res2h_db_close(first);
    changes = NULL;
    first = NULL;
    next_try = 0;
    text[0] = '\0';
}

/* Until it is there, or the time is over: a computer without a radio never has it, which is no error. */
static void try_to_open(int64_t now)
{
    if (res2h_db_open(FIRST_KEYBOARD, OPEN_READ, &first, NULL, 0) != OK) {
        first = NULL;
        next_try = now < last_try ? now + TRY_EVERY_US : 0;
        return;
    }
    next_try = 0;
    if (res2h_db_subscribe(first, "", &changes) != OK) {
        changes = NULL;
        stop_following();
    }
}

/* Takes what the stream has, before the values are read: a later change makes it ready again. */
static Error take_changes(void)
{
    Error e;

    while ((e = res2h_stream_read(changes, &(char){ 0 }, 1, NULL, 0)) == OK || e == ERROR_STREAM_LOST)
        ;
    return e == ERROR_TIME_LIMIT ? OK : e;
}

static Error read_text(void)
{
    char state[STATE_SIZE];
    Error e = take_changes();

    if (e == OK)
        e = res2h_db_get_text(first, "message", text, sizeof text, NULL);
    if (e == ERROR_NOT_FOUND) { /* nothing to say now */
        text[0] = '\0';
        e = OK;
    }
    if (e == OK)
        e = res2h_db_get_text(first, "state", state, sizeof state, NULL);
    if (e == OK && strcmp(state, "done") == 0)
        stop_following();
    return e;
}

void notice_begin(int64_t now)
{
    last_try = now + TRY_FOR_US;
    next_try = now;
    notice_look(now);
}

void notice_key_came(void)
{
    next_try = 0;
}

Handle *notice_changes(void)
{
    return changes ? HANDLE(changes) : NULL;
}

int64_t notice_next_try(void)
{
    return next_try;
}

bool notice_look(int64_t now)
{
    char before[TEXT_SIZE];

    strcpy(before, text);
    if (!first && next_try && now >= next_try)
        try_to_open(now);
    if (first && read_text() != OK) /* such as ERROR_GONE, when the radio goes away */
        stop_following();
    return strcmp(before, text) != 0;
}

const char *notice_text(void)
{
    return text;
}
