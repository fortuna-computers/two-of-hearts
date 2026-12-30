#include "beep.h"

#include <stdint.h>

#include "stream.h"

Error beep(void)
{
    /* Our bank, its instrument 0, and a note of it. */
    static const uint8_t bytes[] = { 0xb0, 0x00, 0x01, 0xc0, 0x00, 0x90, 0x51, 0x64 };
    Stream *notes;
    Error error = stream_open("/dev/audio/midi", OPEN_WRITE, &notes, 0);

    if (error != OK)
        return error;
    /* Without waiting: the queue of a new stream is empty, and holds much more than this. */
    error = stream_write(notes, bytes, sizeof bytes, NULL, 0);
    Error closed = stream_close(notes);
    return error != OK ? error : closed;
}
