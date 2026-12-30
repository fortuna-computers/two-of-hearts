/* Copies its `input` to its `output` until the end, and returns 3. After an error, its number. */
#include "resources.h"

int main(void)
{
    static char data[4096];
    Stream *input, *output;
    size_t got;
    Error e = get_inherited_stream("input", &input);

    if (e == OK)
        e = get_inherited_stream("output", &output);
    while (e == OK) {
        e = stream_read(input, data, sizeof data, &got, FOREVER);
        if (e == OK)
            e = stream_write(output, data, got, NULL, FOREVER);
    }
    return e == ERROR_STREAM_END ? 3 : (int)e;
}
