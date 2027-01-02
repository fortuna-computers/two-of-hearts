/* A small ported server, for test/user/posix.py: gives each line back to who sent it, several at once.
 * posix-serve [PORT] */
#include <arpa/inet.h>
#include <err.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MOST 8

typedef struct {
    char line[200];
    size_t size;
} Visitor;

static struct pollfd all[1 + MOST]; /* the first is the server */
static Visitor visitors[1 + MOST];
static nfds_t count = 1;

static void welcome(void)
{
    struct sockaddr_in address;
    socklen_t size = sizeof address;
    const int number = accept(all[0].fd, (struct sockaddr *)&address, &size);

    if (number < 0)
        err(1, "accept");
    if (count == 1 + MOST) {
        close(number);
        return;
    }
    printf("%s has come\n", inet_ntoa(address.sin_addr));
    visitors[count] = (Visitor){ .size = 0 };
    all[count++] = (struct pollfd){ .fd = number, .events = POLLIN };
}

/* false: it has gone. */
static bool answer(int number, Visitor *visitor)
{
    const ssize_t got = recv(number, visitor->line + visitor->size, sizeof visitor->line - visitor->size, 0);
    char *end;

    if (got <= 0)
        return false;
    visitor->size += (size_t)got;
    while ((end = memchr(visitor->line, '\n', visitor->size))) {
        const size_t size = (size_t)(end + 1 - visitor->line);

        if (send(number, visitor->line, size, MSG_NOSIGNAL) < 0)
            return false;
        visitor->size -= size;
        memmove(visitor->line, end + 1, visitor->size);
    }
    return visitor->size < sizeof visitor->line;
}

int main(int arg_count, char **args)
{
    struct sockaddr_in address = { .sin_family = AF_INET };
    const int on = 1;

    if (arg_count < 2) /* as on Linux when the tests are built */
        return 0;
    setlinebuf(stdout);
    address.sin_port = htons((uint16_t)atoi(args[1]));
    all[0] = (struct pollfd){ .fd = socket(AF_INET, SOCK_STREAM, 0), .events = POLLIN };
    if (setsockopt(all[0].fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on) < 0 ||
        bind(all[0].fd, (struct sockaddr *)&address, sizeof address) < 0 || listen(all[0].fd, MOST) < 0)
        err(1, "port %s", args[1]);
    printf("serving\n");
    for (;;) {
        if (poll(all, count, -1) < 0)
            err(1, "poll");
        for (nfds_t i = count; i-- > 1;)
            if (all[i].revents && !answer(all[i].fd, &visitors[i])) {
                close(all[i].fd);
                all[i] = all[--count];
                visitors[i] = visitors[count];
                printf("one has gone\n");
            }
        if (all[0].revents)
            welcome();
    }
}
