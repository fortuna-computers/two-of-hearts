/* What the files of `play` share. What it does: doc/user/play.md */
#ifndef PLAY_H
#define PLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "program-types.h" /* Handle */
#include "soundfiles/audiofile.h"
#include "soundfiles/midifile.h"

#define JUMP_SECONDS 5

/* A place in a file and its length are counted in units, `per_second` of them: the frames of samples, or the
 * milliseconds of notes. */

/* ---- text.c: only calculations ---- */

typedef enum { GO_ON, GO_NEXT, GO_QUIT } Go;

/* What the user asked for. */
typedef struct {
    Go go;
    bool change_pause;
    int jumps; /* to the right; below 0, to the left */
} Commands;

/* Where the keys stopped in the middle of an arrow. All zeros at the start. */
typedef struct {
    enum { KEYS_PLAIN, KEYS_ESCAPE, KEYS_BRACKET } state;
} KeyReader;

/* Adds to *commands what these bytes of a terminal ask for. */
void read_keys(KeyReader *reader, const char *bytes, size_t size, Commands *commands);

/* "3:25", or "1:02:03" from an hour on. */
void write_time(char *to, size_t size, uint32_t units, uint32_t per_second);

/* Such as "44100 Hz, 16-bit, stereo, 3:25". */
void write_about(char *to, size_t size, const AudioInfo *info);
void write_about_notes(char *to, size_t size, const MidiFileInfo *info);

/* The place after so many jumps, from 0 to length. */
uint32_t jump_target(uint32_t place, int jumps, uint32_t per_second, uint32_t length);

/* ---- terminal.c: the terminal, if there is one, and "stop" ---- */

/* From here on "stop" doesn't end the program. */
Error terminal_begin(bool quiet);

/* Puts the terminal's settings back. */
void terminal_end(void);

/* Waits for a key, for "stop", or until `sound`, which can be NULL, takes more: *ready. At most limit_ms. */
Error terminal_wait(Handle *sound, uint32_t limit_ms, Commands *commands, bool *ready);

/* The line with the time. Writes only if the second or the pause changed. */
void show_time(uint32_t place, uint32_t length, uint32_t per_second, bool paused);

/* After the last one of a file: the next one begins on another line. */
void end_time(void);

/* "NAME: ABOUT", unless quiet. */
void show_about(const char *name, const char *about);

/* In `error`. */
void show_error(const char *name, Error error);
void show_no_stream(void);

/* ---- samples.c, notes.c ---- */

typedef enum {
    PLAYED,    /* to its end, or until the user wanted the next one */
    FAILED,    /* this one; the message was written */
    NO_STREAM, /* all those of /dev/audio are taken: the next file would fail too */
    QUIT,
} Result;

/* They close the file. */
Result play_samples(const char *name, AudioFile *file, const AudioInfo *info);
Result play_notes(const char *name, MidiFile *file, const MidiFileInfo *info);

/* Microseconds since the computer started. */
int64_t time_now(void);

#endif
