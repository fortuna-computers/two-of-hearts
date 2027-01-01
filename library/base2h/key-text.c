/* base2h: names as parts of keys. */
#include "key-text.h"

void key_text_write(const char *name, char *key)
{
    for (; *name; name++) {
        if (*name == '~' || *name == '/') {
            *key++ = '~';
            *key++ = *name == '~' ? '0' : '1';
        } else {
            *key++ = *name;
        }
    }
    *key = '\0';
}
