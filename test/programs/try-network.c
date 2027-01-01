/* For Andre to try base2h's network.
 *   serve PORT     answers a browser, such as http://localhost:8080, with a page that says which address asks, until it
 *                  is stopped; with a third argument, a number, only so many times
 *   get ADDRESS    the first lines of the page of a computer, such as example.com; a second one is the port, else 80
 * In the end "all done" and 0, or what failed and 1. Also run by test/user/library.py. */
#define _DEFAULT_SOURCE /* stpcpy */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define LIMIT_MS 10000
#define SHOWN 400 /* bytes of a page */

static int failed(const char *what, Error e)
{
    say("failed: %s: %s\n", what, res2h_error_text(e));
    return 1;
}

/* Reads the question, which ends with an empty line, and answers. */
static Error answer(B2hConnection *visitor)
{
    static char text[2048];
    B2hConnectionInfo info;
    size_t size = 0, got;
    Error e = b2h_network_info(visitor, &info);

    while (e == OK && size < sizeof text - 1) {
        e = b2h_network_receive(visitor, text + size, sizeof text - 1 - size, &got, LIMIT_MS);
        if (e != OK)
            return e;
        size += got;
        text[size] = '\0';
        if (strstr(text, "\r\n\r\n"))
            break;
    }
    if (e != OK)
        return e;
    say("%s asks, from port %d\n", info.there.address, info.there.port);

    char *end = stpcpy(text, "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n<h1>Two of Hearts</h1><p>You are ");

    end = stpcpy(stpcpy(end, info.there.address), ".</p>\n");
    e = b2h_network_send(visitor, text, (size_t)(end - text), NULL, LIMIT_MS);
    if (e == OK)
        e = b2h_network_end_sending(visitor);
    while (e == OK) /* until the other side ends too */
        e = b2h_network_receive(visitor, text, sizeof text, NULL, LIMIT_MS);
    return e == ERROR_STREAM_END ? OK : e;
}

static int serve(int port, int times)
{
    B2hServer *server;
    B2hConnection *visitor;
    Error e = b2h_network_serve(NULL, (uint16_t)port, &server);

    if (e != OK)
        return failed("serve", e);
    say("serving port %d\n", port);
    for (int i = 0; times == 0 || i < times; i++) {
        e = b2h_network_visitor(server, &visitor, FOREVER);
        if (e != OK)
            return failed("visitor", e);
        e = answer(visitor);
        if (e != OK) /* a browser also opens some that it doesn't use */
            say("a visitor: %s\n", res2h_error_text(e));
        b2h_network_close(visitor);
    }
    b2h_network_serve_end(server);
    say("all done\n");
    return 0;
}

static int get(const char *address, int port)
{
    static char text[SHOWN + 1];
    B2hConnection *c;
    size_t size = 0, got;
    Error e = b2h_network_connect(address, (uint16_t)port, &c, LIMIT_MS);

    if (e != OK)
        return failed(address, e);

    const char *const question[] = { "GET / HTTP/1.0\r\nHost: ", address, "\r\n\r\n" };

    for (int i = 0; i < 3 && e == OK; i++)
        e = b2h_network_send(c, question[i], strlen(question[i]), NULL, LIMIT_MS);
    while (e == OK && size < SHOWN) {
        e = b2h_network_receive(c, text + size, SHOWN - size, &got, LIMIT_MS);
        if (e == OK)
            size += got;
    }
    b2h_network_close(c);
    if (e != OK && e != ERROR_STREAM_END)
        return failed(address, e);
    text[size] = '\0';
    say("%s\nall done\n", text);
    return 0;
}

int main(int count, char **args)
{
    if (count > 2 && strcmp(args[1], "serve") == 0)
        return serve(atoi(args[2]), count > 3 ? atoi(args[3]) : 0);
    if (count > 2 && strcmp(args[1], "get") == 0)
        return get(args[2], count > 3 ? atoi(args[3]) : 80);
    say("failed: try-network serve PORT, or try-network get ADDRESS\n");
    return 1;
}
