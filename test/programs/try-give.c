/* For Andre to try giving: a server on localhost starts a worker, and only then hands it its visitors, one after the
 * other. The visitors are this program too. An argument is the port, else 8081. In the end "all done" and 0, or what
 * failed and 1. Also run by test/user/library.py. */
#include <stdlib.h>
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define LIMIT_MS 10000
#define VISITORS 3
#define PATH_SIZE 64

static int failed(const char *what, Error e)
{
    say("failed: %s: %s\n", what, res2h_error_text(e));
    return 1;
}

/* folder "/" name and a digit. */
static void in_folder(char path[PATH_SIZE], const char *folder, const char *name, int number)
{
    char digit[2] = { (char)('0' + number), '\0' };

    strcat(strcat(strcat(strcpy(path, folder), "/"), name), digit);
}

static Error send_text(B2hConnection *c, const char *text)
{
    return b2h_network_send(c, text, strlen(text), NULL, LIMIT_MS);
}

/* Until the other side ends its sending. */
static Error receive_all(B2hConnection *c, char *text, size_t size)
{
    size_t at = 0, got = 0;
    Error e = OK;

    while (e == OK && at < size - 1) {
        e = b2h_network_receive(c, text + at, size - 1 - at, &got, LIMIT_MS);
        if (e == OK)
            at += got;
    }
    text[at] = '\0';
    return e == ERROR_STREAM_END ? OK : e;
}

/* Each message is the path of a visitor; an empty one ends. */
static int worker(const char *paths)
{
    Stream *messages;
    Error e = res2h_stream_open(paths, OPEN_READ, &messages, 0);

    if (e != OK)
        return failed("worker: open", e);
    for (;;) {
        char path[PATH_SIZE], question[32], answer[64];
        size_t got;
        B2hConnection *visitor;

        e = b2h_message_receive(messages, path, sizeof path - 1, &got, NULL, LIMIT_MS);
        if (e != OK)
            return failed("worker: message", e);
        if (got == 0)
            return 0;
        path[got] = '\0';
        e = b2h_network_take(path, &visitor);
        if (e != OK)
            return failed("worker: take", e);
        e = receive_all(visitor, question, sizeof question);
        if (e == OK) {
            strcat(strcpy(answer, "the worker heard: "), question);
            e = send_text(visitor, answer);
        }
        if (e == OK)
            e = b2h_network_end_sending(visitor);
        b2h_network_close(visitor);
        if (e != OK)
            return failed("worker: visitor", e);
    }
}

/* One visitor: accepted here, given to the worker, and answered by it. */
static Error visit(B2hServer *server, uint16_t port, int number, const char *shared, Stream *messages)
{
    char path[PATH_SIZE], question[] = "hello 0", answer[64];
    B2hConnection *mine, *visitor;
    Error e = b2h_network_connect("localhost", port, &mine, LIMIT_MS);

    if (e != OK)
        return e;
    e = b2h_network_visitor(server, &visitor, LIMIT_MS);
    if (e == OK) {
        in_folder(path, shared, "visitor", number);
        e = res2h_give(b2h_network_handle(visitor), path);
        b2h_network_close(visitor); /* only its own */
    }
    if (e == OK)
        e = b2h_message_send(messages, path, strlen(path), LIMIT_MS);
    question[sizeof question - 2] = (char)('0' + number);
    if (e == OK)
        e = send_text(mine, question);
    if (e == OK)
        e = b2h_network_end_sending(mine);
    if (e == OK)
        e = receive_all(mine, answer, sizeof answer);
    if (e == OK)
        say("visitor %d got \"%s\"\n", number, answer);
    b2h_network_close(mine);
    return e;
}

static int serve(const char *program, int port)
{
    char paths[PATH_SIZE], shared[PATH_SIZE], digits[12];
    int at = sizeof digits - 1, number;
    B2hServer *server;
    Stream *messages;
    B2hEnd end;
    Error e = b2h_network_serve("localhost", (uint16_t)port, &server);

    if (e != OK)
        return failed("serve", e);
    in_folder(paths, b2h_process_shared(), "paths", 0);
    e = res2h_create_stream(paths, &(StreamOptions){ .message = PATH_SIZE });
    if (e == OK)
        e = res2h_stream_open(paths, OPEN_WRITE, &messages, 0);
    if (e != OK)
        return failed("messages", e);

    const char *args[] = { "try-give", "worker", paths, NULL };

    e = b2h_process_start(program, args, NULL, NULL, NULL, &number);
    if (e != OK)
        return failed("worker", e);
    say("serving port %d, with worker %d\n", port, number);
    digits[at] = '\0';
    for (int rest = number; rest; rest /= 10)
        digits[--at] = (char)('0' + rest % 10);
    strcat(strcat(strcpy(shared, "/proc/"), digits + at), "/shared");

    for (int i = 1; i <= VISITORS; i++) {
        e = visit(server, (uint16_t)port, i, shared, messages);
        if (e != OK)
            return failed("visitor", e);
    }
    e = b2h_message_send(messages, "", 0, LIMIT_MS);
    if (e == OK)
        e = b2h_process_wait(number, &end, LIMIT_MS);
    if (e != OK)
        return failed("the worker's end", e);
    res2h_stream_close(messages);
    b2h_network_serve_end(server);
    if (end.how != B2H_FINISHED || end.result != 0)
        return 1;
    say("all done\n");
    return 0;
}

int main(int count, char **args)
{
    if (count > 2 && strcmp(args[1], "worker") == 0)
        return worker(args[2]);

    /* The worker is this program, whose path the kernel tells. */
    static char program[256];
    char info[PATH_SIZE];
    Database *own;

    strcpy(info, b2h_process_shared()); /* "/proc/12/shared", and beside it is "info" */
    strcpy(strrchr(info, '/'), "/info");

    Error e = res2h_db_open(info, OPEN_READ, &own, NULL, 0);

    if (e == OK) {
        e = res2h_db_get_text(own, "path", program, sizeof program, NULL);
        res2h_db_close(own);
    }
    if (e != OK)
        return failed("own path", e);
    return serve(program, count > 1 ? atoi(args[1]) : 8081);
}
