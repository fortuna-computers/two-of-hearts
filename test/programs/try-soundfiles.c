/* For Andre to try soundfiles.1: says of each file whose path is an argument, or else of each in /rom/sounds, its
 * format, length, rate and channels, or why it can't be read. In the end "all done" and 0, or what failed and 1. Also
 * run by test/user/library.py. */
#include <string.h>

#include "res2h/res2h.h"
#include "say.h"
#include "soundfiles/audiofile.h"
#include "soundfiles/midifile.h"

#define SOUNDS "/rom/sounds"

/* "1.9 s", from a time in ms. */
static void say_length(uint32_t ms)
{
    say("%d.%d s", (int)(ms / 1000), (int)(ms % 1000 / 100));
}

static void describe(const char *path)
{
    static const char *const names[] = { "WAV", "MP3", "MOD", "XM" };
    MidiFile *midi;
    MidiFileInfo notes;
    AudioFile *sound;
    AudioInfo info;

    /* First, since audiofile refuses a .mid, which has no samples. */
    Error e = midifile_open(path, &midi, &notes);

    if (e == OK) {
        say("%s: MIDI, ", path);
        say_length(notes.length_ms);
        say(", tracks: %d\n", notes.tracks);
        midifile_close(midi);
        return;
    }
    if (e == ERROR_SOUND_FORMAT)
        e = af_open(path, &sound, &info);
    if (e != OK) {
        say("%s: %s\n", path, res2h_error_text(e));
        return;
    }
    say("%s: %s, %s", path, names[info.type], info.exact ? "" : "about ");
    say_length((uint32_t)((uint64_t)info.frames * 1000 / info.rate));
    say(", %d Hz, channels: %d\n", (int)info.rate, info.channels);
    af_close(sound);
}

/* Every file of /rom/sounds, which only the tests' image has. */
static bool describe_sounds(void)
{
    Database *folder;
    Keys *keys = NULL;
    char name[64];
    DbValue value = { 0 }; /* no room for a text: none is asked for */
    Error e = res2h_db_open(SOUNDS, OPEN_READ, &folder, NULL, 0);

    if (e == OK)
        e = res2h_db_keys_start(folder, "", &keys);
    if (e != OK) {
        say("failed: " SOUNDS ": %s. Give the paths of sound files.\n", res2h_error_text(e));
        return false;
    }
    while ((e = res2h_db_keys_next(keys, name, sizeof name, &value)) == OK) {
        char path[sizeof SOUNDS + sizeof name] = SOUNDS "/";

        strcat(path, name);
        describe(path);
    }
    res2h_db_keys_end(keys);
    res2h_db_close(folder);
    return true;
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        describe(argv[i]);
    if (argc < 2 && !describe_sounds())
        return 1;
    say("all done\n");
    return 0;
}
