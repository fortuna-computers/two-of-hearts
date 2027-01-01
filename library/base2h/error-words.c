/* base2h: errors in words. */
#include "error-words.h"

#include <string.h>

#include "../res2h/res2h.h"

Error error_from_words(const char *words)
{
    const char *unknown = res2h_error_text((Error)-1); /* also of the first number after the last error */

    for (int e = OK + 1;; e++) {
        const char *text = res2h_error_text((Error)e);

        if (strcmp(text, unknown) == 0)
            return ERROR_GONE;
        if (strcmp(text, words) == 0)
            return (Error)e;
    }
}
