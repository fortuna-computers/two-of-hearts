/* For Andre to try base2h: lists the folder of the first argument, "/" without one, with the details of each thing, as
 * `ls -l`. A short path is from the current folder. In the end "all done" and 0, or what failed and 1. Also run by
 * test/user/library.py. */
#include <string.h>

#include "base2h/base2h.h"
#include "res2h/res2h.h"
#include "say.h"

static const char *const types[] = { "file", "folder", "link", "stream", "block", "database" };

static bool list(const char *path)
{
    static B2hFileInfo item;
    static char full[1024], one[1024], to[1024];
    B2hFolder *folder;
    Error e = b2h_program_full_path(path, full, sizeof full);

    if (e == OK)
        e = b2h_folder_open(full, &folder);
    if (e != OK) {
        say("failed: %s: %s\n", path, res2h_error_text(e));
        return false;
    }
    say("%s has:\n", full);
    while ((e = b2h_folder_next(folder, &item)) == OK) {
        say("  %s  %s  %d bytes", item.name, types[item.type], (int)item.size);
        if (item.changed_us != 0)
            say(", changed %d days after 1970", (int)(item.changed_us / 86400000000));
        if (item.read_only)
            say(", read only");
        if (item.executable)
            say(", executable");
        if (item.type == B2H_LINK && strlen(full) + strlen(item.name) + 2 < sizeof one) {
            strcat(strcat(strcpy(one, full), "/"), item.name);
            if (b2h_link_target(one, to, sizeof to) == OK)
                say(", leads to %s", to);
        }
        say("\n");
    }
    b2h_folder_close(folder);
    if (e != ERROR_KEYS_END) {
        say("failed: %s: %s\n", path, res2h_error_text(e));
        return false;
    }
    return true;
}

int main(int count, char **args)
{
    if (!list(count > 1 ? args[1] : "/"))
        return 1;
    say("all done\n");
    return 0;
}
