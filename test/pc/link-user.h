/* For the tests of the emulator's link: a user of its socket. */
#ifndef LINK_USER_H
#define LINK_USER_H

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "test.h"

/* Connects to the emulator that has this folder. -1 if none is there. */
static inline int connect_once(const char *folder)
{
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    int folder_fd = open(folder, O_PATH | O_CLOEXEC);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

    /* A folder's own path may be too long. */
    snprintf(address.sun_path, sizeof address.sun_path, "/proc/self/fd/%d/link", folder_fd);
    if (connect(fd, (struct sockaddr *)&address, sizeof address) < 0) {
        close(fd);
        fd = -1;
    }
    if (folder_fd >= 0)
        close(folder_fd);
    return fd;
}

/* The same for an emulator that is still starting. */
static inline int connect_to(const char *folder)
{
    int fd = -1;

    WAIT_SOON((fd = connect_once(folder)) >= 0);
    CHECK(fd >= 0);
    if (fd < 0)
        test_end();
    return fd;
}

#endif
