/* base2h, Wi-Fi, by a program that uses the library. test/kernel/library-wifi.c starts it with a false Wi-Fi, and makes
 * happen what each part waits for. The first argument is a letter:
 *   j NAME [PASSWORD]   joins, with no limit. Returns the Error of the join
 *   l NAME              joins with a limit that passes. 0: with a limit of 0
 *   f NAME              forgets. Returns the Error
 *   b, n, s             bad names, no Wi-Fi, and a search: 0, or the line of the first thing that wasn't as it should,
 *                       which it also logs */
#include <string.h>

#include "base2h/base2h.h"
#include "program.h"
#include "res2h/res2h.h"

#define LIMIT_MS 60000
#define NAME_33 "123456789012345678901234567890123"

#define NEED(condition)            \
    do {                           \
        if (!(condition))          \
            return fail(__LINE__); \
    } while (0)

static int fail(int line)
{
    char text[] = "failed in line 0000";

    for (int i = 0, rest = line; i < 4; i++, rest /= 10)
        text[sizeof text - 2 - i] = (char)('0' + rest % 10);
    LOG(text);
    return line;
}

static int bad_names(void)
{
    static const char *const names[] = { NULL, "", NAME_33 };

    for (int i = 0; i < 3; i++) {
        NEED(b2h_wifi_join(names[i], "x", LIMIT_MS) == ERROR_BAD_REQUEST);
        NEED(b2h_wifi_forget(names[i]) == ERROR_BAD_REQUEST);
    }
    NEED(b2h_wifi_join("home", NAME_33 NAME_33, LIMIT_MS) == ERROR_BAD_REQUEST);
    NEED(b2h_wifi_forget("home") == ERROR_NOT_FOUND);
    return 0;
}

static int no_wifi(void)
{
    B2hWifiSearch *search = (B2hWifiSearch *)1;

    NEED(b2h_wifi_search_open(&search) == ERROR_FILE_NOT_FOUND && !search);
    NEED(b2h_wifi_join("home", NULL, LIMIT_MS) == ERROR_FILE_NOT_FOUND);
    NEED(b2h_wifi_forget("home") == ERROR_FILE_NOT_FOUND);
    return 0;
}

/* Lists until there are so many, each time after a change. */
static Error list_until(B2hWifiSearch *search, B2hWifiNetwork *list, int most, int *count, int wanted)
{
    Error e;

    do
        e = b2h_wifi_search_list(search, list, most, count, LIMIT_MS);
    while (e == OK && *count != wanted);
    return e;
}

static const B2hWifiNetwork *find(const B2hWifiNetwork *list, int count, const char *name)
{
    for (int i = 0; i < count; i++)
        if (strcmp(list[i].name, name) == 0)
            return &list[i];
    return NULL;
}

/* The test hears three networks after the first "waiting", and lets them all go after the second. */
static int search(void)
{
    B2hWifiSearch *s;
    B2hWifiNetwork list[4];
    const B2hWifiNetwork *n;
    int count = -1;

    NEED(b2h_wifi_search_open(&s) == OK);
    NEED(b2h_wifi_search_list(s, list, 4, &count, 0) == OK && count == 0); /* the first doesn't wait */
    NEED(b2h_wifi_search_list(s, list, 4, &count, 20) == ERROR_TIME_LIMIT && count == 0);
    LOG("waiting");
    NEED(list_until(s, list, 4, &count, 3) == OK);
    n = find(list, count, "home");
    NEED(n && n->signal == -60 && n->needs_password);
    n = find(list, count, "a/b~ c");
    NEED(n && n->signal == -71 && !n->needs_password);
    n = find(list, count, "caf\xc3\xa9");
    NEED(n && n->signal == -80);

    /* No more than asked for. */
    LOG("waiting");
    NEED(b2h_wifi_search_list(s, list, 2, &count, LIMIT_MS) == OK && count == 2);

    Wait wait = { .handle = b2h_wifi_search_handle(s), .wanted = WAIT_READ };

    LOG("waiting");
    NEED(res2h_wait(&wait, 1, LIMIT_MS) == OK);
    NEED(list_until(s, list, 4, &count, 0) == OK);
    b2h_wifi_search_close(s);
    b2h_wifi_search_close(NULL);
    return 0;
}

int main(int count, char **args)
{
    const char *name = count > 2 ? args[2] : NULL;

    LOG("");
    switch (count > 1 ? args[1][0] : 0) {
    case 'j':
        return b2h_wifi_join(name, count > 3 ? args[3] : NULL, FOREVER);
    case 'l':
        return b2h_wifi_join(name, NULL, 100);
    case '0':
        return b2h_wifi_join(name, "", 0);
    case 'f':
        return b2h_wifi_forget(name);
    case 'b':
        return bad_names();
    case 'n':
        return no_wifi();
    case 's':
        return search();
    default:
        return fail(__LINE__);
    }
}
