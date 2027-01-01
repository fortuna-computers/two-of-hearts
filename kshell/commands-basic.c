/* The date, the log, and how kshell and the computer end. */
#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "database.h"
#include "internal.h"
#include "kernel.h"
#include "log.h"
#include "part.h"
#include "platform.h"
#include "resolver/folder.h"

/* ---- date ---- */

static int64_t zone_us(void)
{
    return clock_minutes_east() * INT64_C(60000000);
}

/* Is it like the pattern, in which a 0 is any digit? */
static bool has_form(const char *word, const char *pattern)
{
    for (; *word && *pattern; word++, pattern++)
        if (*pattern == '0' ? *word < '0' || *word > '9' : *word != *pattern)
            return false;
    return *word == *pattern;
}

/* From the local date and time, as they are typed, to UTC. */
static bool read_date(const char *day, const char *time, int64_t *utc)
{
    char text[DATE_SIZE];
    bool seconds = has_form(time, "00:00:00");

    if (!has_form(day, "0000-00-00") || (!seconds && !has_form(time, "00:00")))
        return false;
    snprintf(text, sizeof text, "%.10sT%.8s%sZ", day, time, seconds ? "" : ":00");
    if (!folder_date_from_text(text, utc))
        return false;
    *utc -= zone_us();
    return true;
}

static Error show_date(Database *db)
{
    char text[DATE_SIZE];
    int64_t utc;
    bool trusted;
    Error e = db_get_int(db, "time_us", &utc);

    if (e == OK)
        e = db_get_bool(db, "trusted", &trusted);
    if (e != OK)
        return e;
    folder_date_to_text(utc + zone_us(), text);
    text[10] = ' '; /* in place of the T */
    kshell_print(COLOR_NORMAL, "%.19s\n", text);
    if (!trusted)
        kshell_print(COLOR_NORMAL, "nobody has set it since the start\n");
    return OK;
}

static Error set_date(Database *db, int64_t utc)
{
    Error e = db_set_int(db, "time_us", utc);

    if (e == OK)
        e = db_flush(db);
    if (e != OK)
        db_undo(db); /* or db_close would try again */
    return e;
}

static void run_date(unsigned count, char **words)
{
    Database *db;
    int64_t utc = 0;

    if (count == 1) {
        kshell_print(COLOR_ERROR, "usage: date [DATE] [TIME]\n");
        return;
    }
    bool good = count == 0 || read_date(words[0], words[1], &utc);
    if (good) {
        Error e = db_open("/dev/clock", count ? OPEN_WRITE : OPEN_READ, &db, NULL, OPEN_LIMIT_MS);

        if (e == OK) {
            if (count)
                e = set_date(db, utc);
            good = e != ERROR_BAD_REQUEST; /* a year that the clock doesn't take */
            if (e == OK)
                e = show_date(db);
            db_close(db);
        }
        if (good && e != OK)
            kshell_print(COLOR_ERROR, "/dev/clock: %s\n", error_text(e));
    }
    if (!good)
        kshell_print(COLOR_ERROR, "not a date; such as 2026-12-28 14:30\n");
}

/* ---- The others ---- */

static void run_log(unsigned count, char **words)
{
    (void)count;
    (void)words;
    kshell_print_log(log_read);
    output_show_end();
}

static void run_restart(unsigned count, char **words)
{
    bool empty = count == 1 && strcmp(words[0], "empty") == 0;

    if (count > 0 && !empty) {
        kshell_print(COLOR_ERROR, "usage: restart [empty]\n");
        return;
    }
    if (part_after_crash()) /* kernel_restart waits for threads that are frozen */
        platform_restart(empty);
    if (empty)
        kernel_restart_empty();
    kernel_restart();
}

static void run_off(unsigned count, char **words)
{
    (void)count;
    (void)words;
    kernel_power_off();
}

static void run_exit(unsigned count, char **words)
{
    (void)count;
    (void)words;
    kshell_close();
}

const KshellCommand basic_commands[] = {
    { "date", "[DATE] [TIME]", "shows the date and time, or sets them", false, run_date, NULL },
    { "log", "", "shows the kernel's log", true, run_log, NULL },
    { "restart", "[empty]", "restarts the computer; empty: without drivers, for tests", true, run_restart, NULL },
    { "off", "", "closes everything, so that the power can be turned off", false, run_off, NULL },
    { "exit", "", "leaves kshell, and the programs go on", false, run_exit, NULL },
    { 0 },
};
