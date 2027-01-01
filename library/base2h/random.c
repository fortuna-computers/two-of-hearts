/* base2h: random bytes, from /dev/random: doc/internals/system.md. */
#include "random.h"

#include "../res2h/res2h.h"

Error b2h_random(void *to, size_t size)
{
    Stream *random;
    Error e = res2h_stream_open("/dev/random", OPEN_READ, &random, 0);

    if (e != OK)
        return e;
    for (size_t done = 0, got = 0; e == OK && done < size; done += got) {
        got = 0;
        e = res2h_stream_read(random, (char *)to + done, size - done, &got, 0);
    }
    res2h_stream_close(random);
    return e;
}
