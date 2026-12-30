/* The commands on programs, threads and memory: "ps", "tasks", "heap", "ram" and "wram". */
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "platform.h"
#include "platform_limits.h"
#include "process.h"

/* qsort may allocate memory, which can't be done after a crash. */
static void sort(void *items, size_t count, size_t size, bool (*before)(const void *, const void *))
{
    unsigned char *first = items;

    for (size_t i = 1; i < count; i++)
        for (unsigned char *item = first + i * size;
             item > first && before(item, item - size); item -= size)
            for (size_t byte = 0; byte < size; byte++) {
                unsigned char moved = item[byte];

                item[byte] = item[byte - size];
                item[byte - size] = moved;
            }
}

/* ---- Threads ---- */

static ThreadInfo threads[KSHELL_THREADS];

/* Reads them all, and returns how many are in the array. *more: those that didn't fit. */
static size_t read_threads(size_t *more)
{
    size_t count = threads_list(threads, KSHELL_THREADS);

    *more = count > KSHELL_THREADS ? count - KSHELL_THREADS : 0;
    return count - *more;
}

const ThreadInfo *kshell_list_threads(size_t *count, size_t *more)
{
    *count = read_threads(more);
    return threads;
}

typedef char Text[32];

static const char *time_text(uint64_t us, Text text)
{
    if (us == CPU_TIME_UNKNOWN)
        return "-";
    snprintf(text, sizeof(Text), "%" PRIu64 ".%03u s", us / 1000000, (unsigned)(us / 1000 % 1000));
    return text;
}

static const char *stack_text(const ThreadInfo *t, Text text)
{
    if (t->stack == 0)
        return "-";
    snprintf(text, sizeof(Text), "%zu of %zu", t->stack_used, t->stack);
    return text;
}

static const char *priority_text(int priority)
{
    switch (priority) {
    case PRIORITY_PROGRAM_LOW: return "program low";
    case PRIORITY_PROGRAM_NORMAL: return "program normal";
    case PRIORITY_PROGRAM_HIGH: return "program high";
    case PRIORITY_LOW: return "low";
    case PRIORITY_NORMAL: return "normal";
    case PRIORITY_HIGH: return "high";
    default: return "-";
    }
}

/* The most processor time first, and the unknown last. */
static bool more_time(const void *a, const void *b)
{
    /* + 1: unknown becomes 0 */
    return ((const ThreadInfo *)a)->cpu_us + 1 > ((const ThreadInfo *)b)->cpu_us + 1;
}

static void run_tasks(unsigned count, char **words)
{
    uint64_t now = time_now_us();
    size_t more, listed = read_threads(&more);

    (void)count;
    (void)words;
    sort(threads, listed, sizeof threads[0], more_time);
    kshell_print(COLOR_DIM, "%-15s  %-14s  %12s  %6s  %s\n", "name", "priority", "time", "%",
                 "stack used");
    for (size_t i = 0; i < listed; i++) {
        const ThreadInfo *t = &threads[i];
        Text time, percent = "-", stack;

        if (t->cpu_us != CPU_TIME_UNKNOWN && now > 0)
            snprintf(percent, sizeof percent, "%u.%u", (unsigned)(t->cpu_us * 100 / now),
                     (unsigned)(t->cpu_us * 1000 / now % 10));
        kshell_print(COLOR_NORMAL, "%-15s  %-14s  %12s  %6s  %s\n", t->name,
                     priority_text(t->priority), time_text(t->cpu_us, time), percent,
                     stack_text(t, stack));
    }
    if (more > 0)
        kshell_print(COLOR_NORMAL, "and %zu more\n", more);
}

/* ---- Programs ---- */

/* Together, since only one command runs at a time, and "ps 12" needs the second one only after the first. */
static union {
    ProcessInfo programs[KSHELL_PROGRAMS];
    ProcessThreadInfo threads[KSHELL_THREADS];
} lists;

/* What threads has of this one, or all unknown. */
static ThreadInfo info_of(const Thread *thread, size_t thread_count)
{
    for (size_t i = 0; i < thread_count && thread; i++)
        if (threads[i].thread == thread)
            return threads[i];
    return (ThreadInfo){ .cpu_us = CPU_TIME_UNKNOWN };
}

static void show_program_line(const ProcessInfo *p, const ThreadInfo *t)
{
    Text time, stack;

    kshell_print(COLOR_NORMAL, "%6d  %-31s  %12s  %s%s\n", p->number, p->name,
                 time_text(p->cpu_us, time), stack_text(t, stack),
                 p->module ? "  kernel" : p->ending ? "  ending" : "");
}

static void show_threads(int number, size_t thread_count)
{
    const ProcessThreadInfo *list = lists.threads;
    size_t total = process_threads_list(number, lists.threads, KSHELL_THREADS);

    kshell_print(COLOR_DIM, "\n%6s  %-31s  %12s  %s\n", "thread", "name", "time", "stack used");
    for (size_t i = 0; i < total && i < KSHELL_THREADS; i++) {
        ThreadInfo t = info_of(list[i].thread, thread_count);
        Text time, stack;

        kshell_print(COLOR_NORMAL, "%6d  %-31s  %12s  %s\n", list[i].number, list[i].name,
                     time_text(t.cpu_us, time), stack_text(&t, stack));
    }
    if (total > KSHELL_THREADS)
        kshell_print(COLOR_NORMAL, "and %zu more\n", total - KSHELL_THREADS);
}

static void show_program(const ProcessInfo *p, const ThreadInfo *t, size_t thread_count)
{
    Text time, stack;

    kshell_print(COLOR_NORMAL, "number      %d\n", p->number);
    kshell_print(COLOR_NORMAL, "name        %s\n", p->name);
    kshell_print(COLOR_NORMAL, "time        %s\n", time_text(p->cpu_us, time));
    kshell_print(COLOR_NORMAL, "stack used  %s\n", stack_text(t, stack));
    if (p->module) {
        kshell_print(COLOR_NORMAL, "kernel      yes\n");
        return;
    }
    kshell_print(COLOR_NORMAL, "ending      %s\n", p->ending ? "yes" : "no");
    show_threads(p->number, thread_count);
}

static bool lower_number(const void *a, const void *b)
{
    return ((const ProcessInfo *)a)->number < ((const ProcessInfo *)b)->number;
}

bool program_listed(int number)
{
    size_t count = processes_list(lists.programs, KSHELL_PROGRAMS);

    for (size_t i = 0; i < count && i < KSHELL_PROGRAMS; i++)
        if (lists.programs[i].number == number)
            return true;
    return false;
}

static void run_ps(unsigned count, char **words)
{
    size_t more_threads, thread_count = read_threads(&more_threads);
    size_t total = processes_list(lists.programs, KSHELL_PROGRAMS);
    size_t listed = total < KSHELL_PROGRAMS ? total : KSHELL_PROGRAMS;

    sort(lists.programs, listed, sizeof lists.programs[0], lower_number);
    if (count == 1) {
        for (size_t i = 0; i < listed; i++) {
            Text number;

            snprintf(number, sizeof number, "%d", lists.programs[i].number);
            if (strcmp(number, words[0]) == 0) {
                const ProcessInfo program = lists.programs[i]; /* the list of threads takes its place */
                ThreadInfo t = info_of(program.thread, thread_count);

                show_program(&program, &t, thread_count);
                return;
            }
        }
        kshell_print(COLOR_ERROR, "%s: no program has this number; ps lists them\n", words[0]);
        return;
    }
    if (listed == 0) {
        kshell_print(COLOR_NORMAL, "No program is running.\n");
        return;
    }
    kshell_print(COLOR_DIM, "%6s  %-31s  %12s  %s\n", "number", "name", "time", "stack used");
    for (size_t i = 0; i < listed; i++) {
        ThreadInfo t = info_of(lists.programs[i].thread, thread_count);

        show_program_line(&lists.programs[i], &t);
    }
    if (total > listed)
        kshell_print(COLOR_NORMAL, "and %zu older ones\n", total - listed);
}

/* ---- Memory: how much ---- */

static void show_size(const char *name, size_t size)
{
    const size_t kb = 1024, mb = 1024 * kb;
    size_t unit = size >= mb ? mb : kb;

    kshell_print(COLOR_NORMAL, "%-18s  %10zu bytes  %4zu.%zu %s\n", name, size, size / unit,
                 size % unit * 10 / unit, unit == mb ? "MB" : "KB");
}

static void run_heap(unsigned count, char **words)
{
    MemInfo info;

    (void)count;
    (void)words;
    mem_info(&info);
    if (info.total == 0) {
        kshell_print(COLOR_ERROR, "unknown: it was in use when the kernel crashed\n");
        return;
    }
    show_size("total", info.total);
    show_size("free", info.free);
    show_size("largest free piece", info.largest);
}

/* ---- Memory: what is in it ---- */

#define RAM_BYTES 256
#define RAM_MOST (64 * 1024)

/* strtoull alone would also take spaces and signs. */
bool read_number(const char *text, int base, uint64_t most, uint64_t *number)
{
    char *end;

    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        text += 2;
        base = 16;
    }
    if (!isxdigit((unsigned char)text[0]))
        return false;
    errno = 0;
    *number = strtoull(text, &end, base);
    return *end == '\0' && errno == 0 && *number <= most;
}

static bool read_address(const char *text, uintptr_t *address)
{
    uint64_t number;

    if (!read_number(text, 16, UINTPTR_MAX, &number)) {
        kshell_print(COLOR_ERROR, "%s: not an address, which is hexadecimal\n", text);
        return false;
    }
    *address = (uintptr_t)number;
    return true;
}

/* With 16 bytes and an address of 12 digits it fits in 80 columns. */
void print_bytes(const void *from, size_t size)
{
    unsigned char bytes[BYTES_IN_LINE];
    char hex[3 * BYTES_IN_LINE + 1] = "", letters[BYTES_IN_LINE + 1];

    memcpy(bytes, from, size); /* they may change meanwhile */
    for (size_t i = 0; i < size; i++) {
        snprintf(hex + 3 * i, 4, "%02x ", bytes[i]);
        letters[i] = bytes[i] >= ' ' && bytes[i] < 0x7f ? (char)bytes[i] : '.';
    }
    letters[size] = '\0';
    kshell_print(COLOR_NORMAL, "%-*s %s\n", 3 * BYTES_IN_LINE, hex, letters);
}

/* "0000480010a0  54 77 6f 20  Two " */
static void show_bytes(uintptr_t address, size_t size)
{
    kshell_print(COLOR_DIM, "%0*" PRIxPTR "  ", sizeof address > 4 ? 12 : 8, address);
    if (mem_accessible((const void *)address, size, false))
        print_bytes((const void *)address, size);
    else
        kshell_print(COLOR_ERROR, "can't be read\n");
}

static void run_ram(unsigned count, char **words)
{
    uintptr_t address;
    uint64_t size = RAM_BYTES;

    if (!read_address(words[0], &address))
        return;
    if (count == 2 && (!read_number(words[1], 10, RAM_MOST, &size) || size == 0)) {
        kshell_print(COLOR_ERROR, "%s: not a number of bytes, from 1 to %d\n", words[1], RAM_MOST);
        return;
    }
    if (size - 1 > UINTPTR_MAX - address) /* there is nothing after the last address */
        size = (uint64_t)(UINTPTR_MAX - address) + 1;
    for (size_t at = 0; at < size; at += BYTES_IN_LINE)
        show_bytes(address + at, size - at < BYTES_IN_LINE ? (size_t)(size - at) : BYTES_IN_LINE);
}

static void run_wram(unsigned count, char **words)
{
    uintptr_t address;
    unsigned char bytes[BYTES_IN_LINE];
    size_t size = count - 1;

    if (!read_address(words[0], &address))
        return;
    if (size > BYTES_IN_LINE) {
        kshell_print(COLOR_ERROR, "at most %d bytes at once\n", BYTES_IN_LINE);
        return;
    }
    for (size_t i = 0; i < size; i++) {
        uint64_t number;

        if (!read_number(words[1 + i], 16, 0xff, &number)) {
            kshell_print(COLOR_ERROR, "%s: not a byte, from 0 to ff\n", words[1 + i]);
            return;
        }
        bytes[i] = (unsigned char)number;
    }
    if (!mem_accessible((void *)address, size, true)) {
        kshell_print(COLOR_ERROR, "it can't be written there\n");
        return;
    }
    show_bytes(address, size);
    memcpy((void *)address, bytes, size);
    show_bytes(address, size);
}

const KshellCommand system_commands[] = {
    { "ps", "[NUMBER]", "shows the programs, or one", true, run_ps, NULL },
    { "tasks", "", "shows the kernel's threads and the programs'", true, run_tasks, NULL },
    { "heap", "", "shows how much memory is free", true, run_heap, NULL },
    { "ram", "ADDRESS [BYTES]", "shows what is in the memory", true, run_ram, NULL },
    { "wram", "ADDRESS BYTE...", "changes up to 16 bytes of the memory", true, run_wram, NULL },
    { 0 },
};
