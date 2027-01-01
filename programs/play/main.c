/* play [-q] FILE...: plays sound files, one after the other. Full description: doc/user/play.md */
#include <stdio.h>
#include <string.h>

#include "base2h/base2h.h"
#include "play.h"

#define PATH_SIZE 1024

static Result play_file(const char *name)
{
    char path[PATH_SIZE];
    AudioFile *samples;
    AudioInfo info;
    Error e = b2h_program_full_path(name, path, sizeof path);

    if (e == OK) {
        e = af_open(path, &samples, &info);
        if (e == OK)
            return play_samples(name, samples, &info);
    }
    /* Only now: midifile loads the whole file before it looks at it, and refuses one over 4 MB, as most songs are. */
    if (e == ERROR_SOUND_FORMAT) {
        MidiFile *notes;
        MidiFileInfo notes_info;

        e = midifile_open(path, &notes, &notes_info);
        if (e == OK)
            return play_notes(name, notes, &notes_info);
        if (e == ERROR_FILE_TOO_BIG) /* no .mid is so large: it is something else */
            e = ERROR_SOUND_FORMAT;
    }
    show_error(name, e);
    return FAILED;
}

int main(int count, char **args)
{
    bool quiet = count > 1 && strcmp(args[1], "-q") == 0;
    int first = quiet ? 2 : 1, result = 0;

    if (first >= count || args[first][0] == '-') {
        fprintf(stderr, "usage: play [-q] FILE...\n");
        return 2;
    }

    Error e = terminal_begin(quiet);

    if (e != OK) {
        show_error(args[first], e);
        return 1;
    }
    for (int i = first; i < count; i++) {
        Result r = play_file(args[i]);

        if (r == FAILED || r == NO_STREAM)
            result = 1;
        if (r == NO_STREAM || r == QUIT)
            break;
    }
    terminal_end();
    return result;
}
