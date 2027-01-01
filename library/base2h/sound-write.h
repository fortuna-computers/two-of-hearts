/* base2h: writing to /dev/audio, for sound.c and notes.c. */
#ifndef BASE2H_SOUND_WRITE_H
#define BASE2H_SOUND_WRITE_H

#include "error.h"
#include "../res2h/res2h.h"

/* All of it. A message to the program may interrupt a write that has a part in: the rest follows, so that a sample or
 * a message is never cut in the middle. ERROR_INTERRUPTED only if nothing is in. */
static inline Error sound_write_all(Stream *stream, const void *from, size_t size, uint32_t limit_ms)
{
    size_t done = 0;

    do {
        size_t written = 0;
        Error e = res2h_stream_write(stream, (const char *)from + done, size - done, &written, limit_ms);

        done += written;
        if (e != OK && !(e == ERROR_INTERRUPTED && done > 0))
            return e;
    } while (done < size);
    return OK;
}

#endif
