/* For Andre to try base2h's Wi-Fi.
 *   (nothing)      lists the networks in range for 10 s
 *   join NAME      asks for the password on its input, and joins; an empty line is an open network
 *   forget NAME
 * In the end "all done" and 0, or what failed and 1. Also run by test/user/library.py. */
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define SEARCH_US (10 * 1000000)
#define LIMIT_MS 60000
#define NETWORKS_MOST 64

static int failed(const char *what, Error e)
{
    say("failed: %s: %s\n", what, res2h_error_text(e));
    return 1;
}

static int list(void)
{
    static B2hWifiNetwork networks[NETWORKS_MOST];
    B2hWifiSearch *search;
    int64_t now, end;
    int count;
    Error e = b2h_wifi_search_open(&search);

    if (e != OK)
        return failed("search", e);
    e = b2h_clock_uptime(&now);
    end = now + SEARCH_US;
    while (e == OK && now < end) {
        e = b2h_wifi_search_list(search, networks, NETWORKS_MOST, &count, (uint32_t)((end - now) / 1000 + 1));
        if (e == OK) {
            say("%d networks:\n", count);
            for (int i = 0; i < count; i++)
                say("  %s, %d dBm, %s\n", networks[i].name, networks[i].signal,
                    networks[i].needs_password ? "password" : "open");
        } else if (e == ERROR_TIME_LIMIT) {
            e = OK;
        }
        if (e == OK)
            e = b2h_clock_uptime(&now);
    }
    b2h_wifi_search_close(search);
    if (e != OK)
        return failed("search", e);
    say("all done\n");
    return 0;
}

/* One line of the input, without its end. */
static Error read_line(char *line, size_t size)
{
    Stream *input;
    size_t length = 0, got;
    Error e = res2h_get_inherited_stream("input", &input);

    while (e == OK && length < size - 1) {
        e = res2h_stream_read(input, line + length, 1, &got, FOREVER);
        if (e == OK && line[length] == '\n')
            break;
        if (e == OK)
            length += got;
    }
    line[length] = '\0';
    return e == ERROR_STREAM_END ? OK : e;
}

static int join(const char *name)
{
    char password[65];

    say("password (empty: an open network)? ");

    Error e = read_line(password, sizeof password);

    if (e != OK)
        return failed("password", e);
    say("joining %s\n", name);
    e = b2h_wifi_join(name, password, LIMIT_MS);
    if (e != OK)
        return failed(name, e);
    say("all done\n");
    return 0;
}

static int forget(const char *name)
{
    Error e = b2h_wifi_forget(name);

    if (e != OK)
        return failed(name, e);
    say("all done\n");
    return 0;
}

int main(int count, char **args)
{
    if (count == 1)
        return list();
    if (count == 3 && strcmp(args[1], "join") == 0)
        return join(args[2]);
    if (count == 3 && strcmp(args[1], "forget") == 0)
        return forget(args[2]);
    say("failed: try-wifi, try-wifi join NAME, or try-wifi forget NAME\n");
    return 1;
}
