#include "cases.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "lwip/sockets.h"
#include "picture.h"
#include "shapes.h"

#define CASES_PORT 5002

static int listen_for_commands(void)
{
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    const struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(CASES_PORT), .sin_addr.s_addr = htonl(INADDR_ANY)};
    if (listener < 0 || bind(listener, (const struct sockaddr *)&address, sizeof(address)) != 0 ||
        listen(listener, 1) != 0) {
        printf("FAILED: listening on port %d: %s\n", CASES_PORT, strerror(errno));
        return -1;
    }
    return listener;
}

static const char *start_case(void)
{
    if (!picture_restart())
        return "FAILED restarting the video\n";
    video_begin_measure();
    return "GO\n";
}

// Stricter than picture_report(): every buffer must also be within MAX_USED_PERCENT of its time.
static const char *stop_case(void)
{
    const video_stats_t stats = video_end_measure();
    printf("video: ");
    const bool ok = picture_report(&stats) && stats.close_buffers == 0;
    return ok ? "DONE ok\n" : "DONE failed\n";
}

static const char *obey(const char *line)
{
    if (strcmp(line, "START") == 0)
        return start_case();
    if (strcmp(line, "STOP") == 0)
        return stop_case();
    if (strcmp(line, "SHAPES") == 0)
        return shapes_show() ? "GO\n" : "FAILED showing the shapes\n";
    return "FAILED unknown command\n";
}

// Until the PC closes the connection.
static void serve(int client)
{
    char line[16];
    size_t length = 0;
    char c;
    while (recv(client, &c, 1, 0) == 1) {
        if (c == '\n') {
            line[length] = '\0';
            const char *answer = obey(line);
            if (send(client, answer, strlen(answer), 0) < 0)
                printf("the answer could not be sent: %s\n", strerror(errno));
            length = 0;
        } else if (length < sizeof(line) - 1) {
            line[length++] = c;
        }
    }
}

void cases_run(void)
{
    const int listener = listen_for_commands();
    if (listener < 0)
        return;
    while (true) {
        const int client = accept(listener, NULL, NULL);
        if (client < 0) {
            printf("FAILED: accepting a connection: %s\n", strerror(errno));
            return;
        }
        serve(client);
        close(client);
    }
}
