/* For Andre to try base2h: counts how many times it was run, in /settings/try-settings, so that after a restart it
 * goes on. With the argument "reset" it starts again. In the end "all done" and 0, or what failed and 1. Also run by
 * test/user/library.py. */
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

#define APP "try-settings"

int main(int count, char **args)
{
    Error e;

    if (count > 1 && strcmp(args[1], "reset") == 0) {
        e = b2h_settings_reset(APP, "runs");
        if (e == OK)
            say("The count starts again.\n");
    } else {
        int runs = (int)b2h_settings_get_int(APP, "runs", 0) + 1;

        say("This is run %d.\n", runs);
        e = b2h_settings_set_int(APP, "runs", runs);
    }
    if (e != OK) {
        say("failed: %s\n", res2h_error_text(e));
        return 1;
    }
    say("all done\n");
    return 0;
}
