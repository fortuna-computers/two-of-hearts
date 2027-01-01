/* base2h: the messages of a database's subscription. */
#include "changes.h"

Error changes_take(Stream *changes, uint32_t limit_ms)
{
    Error e = res2h_stream_read(changes, NULL, 0, NULL, limit_ms);

    if (e == ERROR_TIME_LIMIT && limit_ms == 0)
        return OK;
    while (e == OK) {
        e = res2h_stream_read(changes, NULL, 0, NULL, 0);
        if (e == ERROR_TIME_LIMIT)
            return OK;
    }
    return e;
}
