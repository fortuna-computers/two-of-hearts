/* Time, the locale, random bytes and the marks of float, from core.1. The first argument is a letter that says what to
 * do. Ends with 0, or with the line of what was wrong; in the tables, with 10000 or 20000 and the number of the case. */
#define _GNU_SOURCE
#include <errno.h>
#include <fenv.h>
#include <float.h>
#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/random.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "c-children.h"
#include "program.h"

typedef struct {
    const char *zone;
    int64_t time;
    int fields[9];
    int east;
    const char *text;
} Conversion;

typedef struct {
    const char *zone;
    int wrong[9];
    int64_t time;
    int right[9];
} Repair;

#include "c-time.h"

#define FAILS(call, with) (errno = 0, (call) == -1 && errno == (with))
#define COUNT(list) (sizeof(list) / sizeof(list)[0])

static void to_log(const char *format, const char *first, const char *second)
{
    FILE *log = fopen("/dev/log", "w");

    if (log) {
        fprintf(log, format, first, second);
        fclose(log);
    }
}

static struct tm tm_of(const int fields[9])
{
    return (struct tm){ .tm_sec = fields[0], .tm_min = fields[1], .tm_hour = fields[2], .tm_mday = fields[3],
                        .tm_mon = fields[4], .tm_year = fields[5], .tm_wday = fields[6], .tm_yday = fields[7],
                        .tm_isdst = fields[8] };
}

static bool is_tm(const struct tm *tm, const int fields[9])
{
    return tm->tm_sec == fields[0] && tm->tm_min == fields[1] && tm->tm_hour == fields[2] && tm->tm_mday == fields[3] &&
           tm->tm_mon == fields[4] && tm->tm_year == fields[5] && tm->tm_wday == fields[6] && tm->tm_yday == fields[7] &&
           tm->tm_isdst == fields[8];
}

/* ---- Dates, compared with the PC's ---- */

static int table(void)
{
    static char text[1000];

    for (size_t i = 0; i < COUNT(conversions); i++) {
        const Conversion *c = &conversions[i];
        time_t time = c->time;
        struct tm tm, utc;

        NEED(setenv("TZ", c->zone, 1) == 0);
        if (!localtime_r(&time, &tm) || !is_tm(&tm, c->fields) || tm.tm_gmtoff != c->east)
            return 10000 + (int)i;
        if (strftime(text, sizeof text, FORMAT, &tm) != strlen(c->text) || strcmp(text, c->text) != 0) {
            to_log("\"%.400s\", and not \"%.400s\"\n", text, c->text);
            return 10000 + (int)i;
        }
        if (mktime(&tm) != time || !is_tm(&tm, c->fields) || !gmtime_r(&time, &utc) || timegm(&utc) != time)
            return 10000 + (int)i;
    }
    for (size_t i = 0; i < COUNT(repairs); i++) {
        struct tm tm = tm_of(repairs[i].wrong);

        NEED(setenv("TZ", repairs[i].zone, 1) == 0);
        if (mktime(&tm) != repairs[i].time || !is_tm(&tm, repairs[i].right))
            return 20000 + (int)i;
    }
    return 0;
}

/* ---- The rest of the dates ---- */

static bool zone_is(const char *name, const char *summer, long west, int daylight_)
{
    tzset();
    return strcmp(tzname[0], name) == 0 && strcmp(tzname[1], summer) == 0 && timezone == west && daylight == daylight_;
}

static int dates(void)
{
    static const char *const unknown[] = { "", ":", "America/Sao_Paulo", ":/etc/localtime", "/nothing", "3", "BRT" };
    time_t start = 0, summer = 1783000000;
    struct tm tm = { 0 };
    char text[64];

    NEED(setenv("TZ", "UTC0", 1) == 0);
    NEED(strcmp(asctime(gmtime(&start)), "Thu Jan  1 00:00:00 1970\n") == 0);
    NEED(strcmp(ctime(&start), "Thu Jan  1 00:00:00 1970\n") == 0);
    NEED(strcmp(ctime_r(&summer, text), "Thu Jul  2 13:46:40 2026\n") == 0);
    NEED(difftime(10, 3) == 7 && difftime(3, 10) == -7);

    NEED(strftime(text, 5, "%Y", gmtime(&start)) == 4 && strftime(text, 4, "%Y", gmtime(&start)) == 0);
    NEED(strftime(text, sizeof text, "%+6Y %4C", gmtime(&start)) == 11 && strcmp(text, "+01970 0019") == 0);

    const char *end = strptime("Thu, 02 Jul 2026 13:46:40 PM rest", "%a, %d %b %Y %H:%M:%S %p", &tm);

    NEED(end && strcmp(end, " rest") == 0 && timegm(&tm) == summer);
    NEED(strptime("99/12/31", "%y/%m/%d", &tm) && tm.tm_year == 99 && tm.tm_mon == 11 && tm.tm_mday == 31);
    NEED(!strptime("2026-13-01", "%Y-%m-%d", &tm) && !strptime("x", "%d", &tm));

    for (size_t i = 0; i < COUNT(unknown); i++) {
        NEED(setenv("TZ", "BRT3", 1) == 0 && zone_is("BRT", "", 10800, 0));
        NEED(setenv("TZ", unknown[i], 1) == 0 && zone_is("UTC", "", 0, 0) && localtime(&summer)->tm_hour == 13);
    }
    NEED(setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1) == 0 && zone_is("CET", "CEST", -3600, 1));

    time_t far = INT64_MAX;

    errno = 0;
    NEED(!gmtime(&far) && errno == EOVERFLOW);
    errno = 0;
    NEED(!localtime(&far) && errno == EOVERFLOW);
    tm = (struct tm){ .tm_year = INT_MAX, .tm_mon = 12, .tm_mday = 1 };
    NEED(FAILS(mktime(&tm), EOVERFLOW));
    return 0;
}

/* Without TZ: the zone of the computer. west: how many minutes, and the name of the zone. */
static int zone_of_setting(const char *west, const char *name)
{
    time_t start = 0;
    char text[64];

    NEED(unsetenv("TZ") == 0 && zone_is(name, "", atoi(west) * 60L, 0));
    NEED(strftime(text, sizeof text, "%s %Z", localtime(&start)) > 0);
    NEED(text[0] == '0' && strcmp(text + 2, name) == 0 && localtime(&start)->tm_gmtoff == -atoi(west) * 60L);
    /* TZ comes first, and without it the setting is back. */
    NEED(setenv("TZ", "AAA2", 1) == 0 && zone_is("AAA", "", 7200, 0));
    NEED(unsetenv("TZ") == 0 && zone_is(name, "", atoi(west) * 60L, 0));
    return 0;
}

/* ---- The clocks ---- */

static int64_t now_ms(clockid_t clock)
{
    struct timespec now;

    return clock_gettime(clock, &now) == 0 ? now.tv_sec * INT64_C(1000) + now.tv_nsec / 1000000 : -1;
}

static int clocks(void)
{
    struct timespec now, step;
    struct timeval value;
    time_t seconds;

    NEED(clock_gettime(CLOCK_REALTIME, &now) == 0 && now.tv_sec > 1700000000);
    NEED(time(&seconds) == seconds && seconds >= now.tv_sec && seconds <= now.tv_sec + 5);
    NEED(gettimeofday(&value, NULL) == 0 && value.tv_sec >= now.tv_sec && value.tv_sec <= now.tv_sec + 5);
    NEED(value.tv_usec >= 0 && value.tv_usec < 1000000 && gettimeofday(NULL, NULL) == 0);
    NEED(timespec_get(&now, TIME_UTC) == TIME_UTC && now.tv_sec >= seconds && timespec_get(&now, TIME_UTC + 1) == 0);

    /* What is read from the open clock is always the present. */
    int64_t last = now_ms(CLOCK_MONOTONIC), first = last;

    NEED(last > 0);
    for (int i = 0; i < 1000; i++) {
        int64_t next = now_ms(CLOCK_MONOTONIC);

        NEED(next >= last);
        last = next;
    }
    NEED(nanosleep(&(struct timespec){ .tv_nsec = 20000000 }, NULL) == 0 && now_ms(CLOCK_MONOTONIC) >= first + 20);

    NEED(clock_getres(CLOCK_MONOTONIC, &step) == 0 && step.tv_sec == 0 && step.tv_nsec == 1000);
    NEED(clock_getres(CLOCK_PROCESS_CPUTIME_ID, &step) == 0 && step.tv_nsec == 1000000);
    NEED(clock_getres(CLOCK_REALTIME, NULL) == 0 && FAILS(clock_getres(77, &step), EINVAL));
    NEED(FAILS(clock_gettime(77, &now), EINVAL) && FAILS(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now), EINVAL));
    return 0;
}

/* Two hours back and then right again. The uptime goes on. */
static int set_clock(void)
{
    struct timespec before, now;
    int64_t up = now_ms(CLOCK_MONOTONIC);

    NEED(clock_gettime(CLOCK_REALTIME, &before) == 0);
    before.tv_sec -= 7200;

    int set = clock_settime(CLOCK_REALTIME, &before), got = clock_gettime(CLOCK_REALTIME, &now);
    int64_t up_now = now_ms(CLOCK_MONOTONIC);

    before.tv_sec += 7200 + (up_now - up) / 1000;
    NEED(clock_settime(CLOCK_REALTIME, &before) == 0);
    NEED(set == 0 && got == 0 && now.tv_sec >= before.tv_sec - 7200 - 10 && now.tv_sec <= before.tv_sec - 7200 + 10);
    NEED(up_now >= up && up_now < up + 10000);

    NEED(FAILS(clock_settime(CLOCK_MONOTONIC, &before), EINVAL));
    NEED(FAILS(clock_settime(CLOCK_REALTIME, &(struct timespec){ .tv_sec = -1 }), EINVAL));
    NEED(FAILS(clock_settime(CLOCK_REALTIME, &(struct timespec){ .tv_sec = INT64_MAX }), EINVAL));
    NEED(FAILS(clock_settime(CLOCK_REALTIME, &(struct timespec){ .tv_nsec = 1000000000 }), EINVAL));
    return 0;
}

/* It grows while the program calculates, and hardly while it sleeps. */
static int processor(void)
{
    clock_t start = clock();
    int64_t up = now_ms(CLOCK_MONOTONIC);
    volatile unsigned number = 1;

    NEED(start >= 0);
    while (clock() < start + 50000) {
        for (int i = 0; i < 100000; i++)
            number = number * 7 + 1;
        NEED(now_ms(CLOCK_MONOTONIC) < up + 20000);
    }
    NEED(now_ms(CLOCK_PROCESS_CPUTIME_ID) >= 50);
    start = clock();
    NEED(nanosleep(&(struct timespec){ .tv_nsec = 300000000 }, NULL) == 0 && clock() < start + 150000);
    return 0;
}

/* ---- Sleeping ---- */

static int64_t slept_us(long ns)
{
    int64_t start, end;

    if (b2h_clock_uptime(&start) != OK || nanosleep(&(struct timespec){ .tv_nsec = ns }, NULL) != 0 ||
        b2h_clock_uptime(&end) != OK)
        return -1;
    return end - start;
}

static int sleeps(void)
{
    struct timespec until, left = { .tv_sec = 5 };

    NEED(slept_us(0) >= 0 && slept_us(1) >= 1 && slept_us(1) < 1000000);
    NEED(slept_us(50000000) >= 50000 && slept_us(50000000) < 2000000);
    NEED(FAILS(nanosleep(&(struct timespec){ .tv_nsec = -1 }, NULL), EINVAL));
    NEED(FAILS(nanosleep(&(struct timespec){ .tv_nsec = 1000000000 }, NULL), EINVAL));
    NEED(FAILS(nanosleep(&(struct timespec){ .tv_sec = -1 }, NULL), EINVAL));

    static const clockid_t both[] = { CLOCK_MONOTONIC, CLOCK_REALTIME };

    for (int i = 0; i < 2; i++) {
        NEED(clock_gettime(both[i], &until) == 0);
        NEED(clock_nanosleep(both[i], TIMER_ABSTIME, &until, &left) == 0); /* it is over already */
        until.tv_nsec += 50000000;
        until.tv_sec += until.tv_nsec / 1000000000;
        until.tv_nsec %= 1000000000;
        NEED(clock_nanosleep(both[i], TIMER_ABSTIME, &until, &left) == 0 && left.tv_sec == 5);
        NEED(now_ms(both[i]) >= until.tv_sec * INT64_C(1000) + until.tv_nsec / 1000000);
    }
    NEED(clock_nanosleep(77, 0, &until, NULL) == EINVAL);
    NEED(clock_nanosleep(CLOCK_THREAD_CPUTIME_ID, 0, &until, NULL) == EINVAL);
    NEED(clock_nanosleep(CLOCK_PROCESS_CPUTIME_ID, 0, &until, NULL) == ENOTSUP);
    return 0;
}

static volatile int came;

static void on_signal(const B2hSignal *signal)
{
    (void)signal;
    came = came + 1;
}

static void send_later(void *data)
{
    (void)data;
    nanosleep(&(struct timespec){ .tv_nsec = 300000000 }, NULL);
    b2h_signal_send(process_own()->number, "hello");
}

/* By a function of process_on_signal, under b2h_signal_on. */
static int interrupted(void)
{
    struct timespec left = { 0 };
    int thread;

    NEED(b2h_signal_on(on_signal) == OK);
    NEED(b2h_thread_start(send_later, NULL, &thread) == OK);
    NEED(FAILS(nanosleep(&(struct timespec){ .tv_sec = 30 }, &left), EINTR) && came == 1);
    NEED(left.tv_sec >= 10 && left.tv_sec < 30 && left.tv_nsec >= 0 && left.tv_nsec < 1000000000);
    NEED(b2h_thread_wait(thread, SOON) == OK && b2h_signal_on(NULL) == OK);
    return 0;
}

/* ---- The locale ---- */

static int locales(void)
{
    static const char *const names[] = { "", "C", "POSIX", "C.UTF-8" };
    char text[8];
    locale_t one = uselocale(NULL);

    for (size_t i = 0; i < COUNT(names); i++) {
        NEED(strcmp(setlocale(LC_ALL, names[i]), "C.UTF-8") == 0 && setlocale(LC_TIME, names[i]));
        NEED(newlocale(LC_ALL_MASK, names[i], NULL) == one && newlocale(LC_TIME_MASK, names[i], one) == one);
    }
    NEED(strcmp(setlocale(LC_ALL, NULL), "C.UTF-8") == 0 && strcmp(setlocale(LC_CTYPE, NULL), "C.UTF-8") == 0);
    NEED(!setlocale(LC_ALL, "pt_BR.UTF-8") && !setlocale(99, "C") && !setlocale(-1, NULL));
    errno = 0;
    NEED(!newlocale(LC_ALL_MASK, "pt_BR", NULL) && errno == ENOENT);

    NEED(one && duplocale(one) == one && uselocale(one) == one && uselocale(LC_GLOBAL_LOCALE) == one);
    freelocale(one);
    NEED(strcmp(localeconv()->decimal_point, ".") == 0 && localeconv()->frac_digits == CHAR_MAX);
    NEED(strcmp(nl_langinfo(CODESET), "UTF-8") == 0 && strcmp(nl_langinfo(DAY_1), "Sunday") == 0);
    NEED(strcmp(nl_langinfo_l(MON_12, one), "December") == 0 && strcmp(nl_langinfo(RADIXCHAR), ".") == 0);

    NEED(strcoll("a", "b") < 0 && strcoll("b", "a") > 0 && strcoll("a", "a") == 0 && strcoll_l("Z", "a", one) < 0);
    NEED(strxfrm(text, "word", sizeof text) == 4 && strcmp(text, "word") == 0 && strxfrm(NULL, "longer", 0) == 6);
    NEED(strtod_l("1.5", NULL, one) == 1.5 && MB_CUR_MAX == 4);
    return 0;
}

/* ---- Random bytes, and the marks of float ---- */

static int random_bytes(void)
{
    static unsigned char first[1000], second[1000];

    NEED(getrandom(first, sizeof first, 0) == sizeof first && getrandom(second, 256, GRND_NONBLOCK) == 256);
    NEED(memcmp(first, second, 256) != 0 && second[256] == 0);
    NEED(getentropy(second, 256) == 0 && memcmp(first, second, 256) != 0 && getentropy(second, 0) == 0);
    NEED(FAILS(getentropy(second, 257), EIO) && FAILS(getrandom(second, 1, 1u << 20), EINVAL));
    return 0;
}

static int marks(void)
{
    volatile float one = 1, three = 3, zero = 0, result;
    volatile double one_double = 1, three_double = 3;
    fexcept_t kept;
    fenv_t whole;

    NEED(feclearexcept(FE_ALL_EXCEPT) == 0 && fetestexcept(FE_ALL_EXCEPT) == 0);
    result = one / three;
    NEED(fetestexcept(FE_ALL_EXCEPT) == FE_INEXACT);
    result = one / zero;
    NEED(fetestexcept(FE_DIVBYZERO) == FE_DIVBYZERO && fegetexceptflag(&kept, FE_ALL_EXCEPT) == 0);
    NEED(feholdexcept(&whole) == 0 && fetestexcept(FE_ALL_EXCEPT) == 0);
    NEED(feraiseexcept(FE_OVERFLOW) == 0 && feupdateenv(&whole) == 0);
    NEED(fetestexcept(FE_OVERFLOW | FE_DIVBYZERO) == (FE_OVERFLOW | FE_DIVBYZERO));
    NEED(feclearexcept(FE_ALL_EXCEPT) == 0 && fesetexceptflag(&kept, FE_DIVBYZERO) == 0);
    NEED(fetestexcept(FE_ALL_EXCEPT) == FE_DIVBYZERO);

    NEED(fegetround() == FE_TONEAREST && FLT_ROUNDS == 1 && fesetround(12345) != 0);

    float nearest = one / three;
    double nearest_double = one_double / three_double;

    NEED(fesetround(FE_DOWNWARD) == 0 && fegetround() == FE_DOWNWARD && FLT_ROUNDS == 3);
    result = one / three;

    bool lower = result < nearest;

    NEED(fesetround(FE_UPWARD) == 0 && FLT_ROUNDS == 2);
#ifdef __riscv /* made in software */
    bool same = one_double / three_double == nearest_double;
#else
    bool same = one_double / three_double > nearest_double;
#endif
    NEED(fesetenv(FE_DFL_ENV) == 0 && fegetround() == FE_TONEAREST && fetestexcept(FE_ALL_EXCEPT) == 0);
    NEED(lower && same);
    return 0;
}

/* ---- Times and memory, in the log ---- */

static int measure(void)
{
    static const struct {
        clockid_t clock;
        const char *name;
    } all[] = { { CLOCK_REALTIME, "CLOCK_REALTIME" }, { CLOCK_MONOTONIC, "CLOCK_MONOTONIC" },
                { CLOCK_PROCESS_CPUTIME_ID, "CLOCK_PROCESS_CPUTIME_ID" } };

    for (size_t i = 0; i < COUNT(all); i++) {
        int64_t start = now_ms(CLOCK_MONOTONIC);
        struct timespec now;
        char each[16];

        for (int n = 0; n < 1000; n++)
            NEED(clock_gettime(all[i].clock, &now) == 0);
        snprintf(each, sizeof each, "%d", (int)(now_ms(CLOCK_MONOTONIC) - start));
        to_log("clock_gettime of %s: %s us\n", all[i].name, each);
    }

    char path[40], text[16];
    int64_t memory;
    Database *info;

    snprintf(path, sizeof path, "/proc/%d/info", process_own()->number);
    NEED(res2h_db_open(path, OPEN_READ, &info, NULL, 0) == OK && res2h_db_get_int(info, "memory", &memory) == OK);
    NEED(res2h_db_close(info) == OK);
    snprintf(text, sizeof text, "%d", (int)memory);
    to_log("%s of this program, with core.1: %s bytes\n", "the memory", text);
    return 0;
}

int main(int count, char **args)
{
    switch (count > 1 ? args[1][0] : '\0') {
    case 't': return table();
    case 'd': return dates();
    case 'z': return zone_of_setting(args[2], args[3]);
    case 'c': return clocks();
    case 's': return set_clock();
    case 'p': return processor();
    case 'n': return sleeps();
    case 'i': return interrupted();
    case 'l': return locales();
    case 'r': return random_bytes();
    case 'f': return marks();
    case 'm': return measure();
    default: return 1;
    }
}
