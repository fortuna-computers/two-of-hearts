/* posix.1: pipes. */
#include "posix.h"

#include <fcntl.h>
#include <unistd.h>

#include "../base2h/process.h"

PUBLIC int pipe2(int numbers[2], int flags)
{
    Stream *reader, *writer;

    if (flags & ~(O_NONBLOCK | O_CLOEXEC))
        return failed(EINVAL);

    Error e = b2h_pipe_create(&reader, &writer);

    if (e != OK)
        return result_of(e);

    int to_read = descriptor_add(reader, O_RDONLY | flags, 0);
    int to_write = to_read < 0 ? -1 : descriptor_add(writer, O_WRONLY | flags, 0);

    if (to_write < 0) {
        int error = errno;

        if (to_read < 0)
            res2h_stream_close(reader);
        else
            descriptor_close(to_read);
        res2h_stream_close(writer);
        return failed(error);
    }
    numbers[0] = to_read;
    numbers[1] = to_write;
    return 0;
}

PUBLIC int pipe(int numbers[2])
{
    return pipe2(numbers, 0);
}
