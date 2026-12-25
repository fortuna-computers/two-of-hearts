/* The kernel's log: one line per call, on the console and in memory (the last 64 KB).
 * Full description: doc/internals/kernel-log.md */
#ifndef LOG_H
#define LOG_H

#include <stdarg.h>
#include <stddef.h>

/* The longest line, without its newline. */
#define LOG_LINE_MAX 256

/* The platform calls it once, before anything logs. */
void log_init(void);

/* part says who is talking, such as "kernel". Not from interrupts. */
void log_info(const char *part, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
void log_error(const char *part, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* Copies the newest whole lines that fit and returns their size. Adds no final zero. */
size_t log_read(char *buf, size_t size);

/* Only for kernel_crash: takes no lock, since the thread that holds it may never run again. */
void log_crash(const char *format, va_list args)
    __attribute__((format(printf, 1, 0)));

#endif
