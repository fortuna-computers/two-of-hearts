/* The kernel's log: one line per call, in memory (the last LOG_SIZE bytes) and from there, by a
 * thread of its own, on the console.
 * Full description: doc/internals/kernel-log.md */
#ifndef LOG_H
#define LOG_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"

/* The longest line, without its newline. */
#define LOG_LINE_MAX 256

/* The platform calls it once, before anything logs. */
void log_init(void);

/* Starts the thread that sends the lines. Until then each call sends its own line. Once. */
void log_start(void);

/* part says who is talking, such as "kernel". Not from interrupts. */
void log_info(const char *part, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
void log_error(const char *part, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* Returns when the console has all the lines that came before the call, or is off. For who is about
 * to end or restart the computer. */
void log_drain(void);

/* Copies the newest whole lines that fit and returns their size. Adds no final zero. After
 * parts_crashed it takes no lock, and a line may be only half there. */
size_t log_read(char *buf, size_t size);

/* Copies whole lines from *position on, at most size bytes and 4 KB, and moves it forward. It counts
 * bytes since the start; 0, for a new reader, is the oldest line in memory. ERROR_NOTHING_NOW: it is
 * at the end. ERROR_STREAM_LOST: its line is gone, and it was moved to the oldest one.
 * ERROR_STREAM_MESSAGE_TOO_LONG: not even one line fits; *got is its length, and it stays. With to
 * NULL it only says whether there is something: OK, or one of the first two. */
Error log_read_from(uint64_t *position, char *to, size_t size, size_t *got);

/* The log's thread calls it after new lines, with no lock held, also while the console is off. It
 * may not log. NULL: nobody; one last call may still be on its way. */
void log_set_listener(void (*new_lines)(void));

/* While it is off, the lines only go to memory: none is on its way any more when this returns. On
 * again, the console gets those it missed, as far as memory still has them. Crashes always go to
 * it, with those lines before them. */
void log_set_console(bool on);

/* Writes a packet of the PC link, whole, between two lines. It goes neither to memory nor to the
 * terminal, and also while the console is off. */
void log_write_packet(const void *bytes, size_t size);

/* For the tests: writes text on the console, after the lines that came before it and never inside a
 * line or packet. It isn't kept in memory, and also goes out while the console is off. After
 * parts_crashed it takes no lock, and doesn't wait for them. */
void log_write_text(const char *text, size_t size);

/* Only for kernel_crash: sends the lines that wait, then this one. Takes no lock, since the thread
 * that holds it may never run again. */
void log_crash(const char *format, va_list args)
    __attribute__((format(printf, 1, 0)));

#endif
