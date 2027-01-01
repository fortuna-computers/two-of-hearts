/* Playing the notes of a .mid: each message is written when its time comes. See play.h. */
#include "play.h"
#include "res2h/res2h.h"

#define CHANNELS 16
#define LATE_US 500000
#define LOOK_MS 250      /* at least so often */
#define MESSAGES_MOST 64 /* without looking at the keys */

typedef struct {
    MidiFile *file;
    uint32_t length_ms;
    Stream *stream;
    int64_t start; /* when the song began, as time_now: moves with a jump and a pause */
    bool paused;
    int64_t place; /* while paused, in microseconds of the song */
    MidiMessage next;
    bool has_next;
    bool ended; /* there are no more messages */
} Player;

/* In microseconds of the song. */
static int64_t place_of(const Player *p)
{
    return p->paused ? p->place : time_now() - p->start;
}

static uint32_t place_ms(const Player *p)
{
    int64_t ms = place_of(p) / 1000;

    return ms < p->length_ms ? (uint32_t)ms : p->length_ms;
}

static Error write_bytes(Player *p, const void *bytes, size_t size)
{
    return res2h_stream_write(p->stream, bytes, size, NULL, FOREVER);
}

static Error silence(Player *p)
{
    uint8_t off[CHANNELS * 3];

    for (int i = 0; i < CHANNELS; i++) {
        off[3 * i] = (uint8_t)(0xb0 | i);
        off[3 * i + 1] = 120;
        off[3 * i + 2] = 0;
    }
    return write_bytes(p, off, sizeof off);
}

static Error change_pause(Player *p)
{
    int64_t place = place_of(p);

    p->paused = !p->paused;
    if (!p->paused) {
        p->start = time_now() - place;
        return OK;
    }
    p->place = place;
    return silence(p);
}

static Error jump(Player *p, int jumps)
{
    /* Silence, and all as at first: a jump back must undo what the song set after that place. */
    static const uint8_t reset[] = { 0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7 };
    uint32_t to = jump_target(place_ms(p), jumps, 1000, p->length_ms);
    Error e = write_bytes(p, reset, sizeof reset);

    if (e == OK)
        e = midifile_seek(p->file, to);
    p->has_next = p->ended = false;
    p->place = to * INT64_C(1000);
    p->start = time_now() - p->place;
    return e;
}

/* When something has to be done: the next message, or the end of the song. */
static int64_t due_of(const Player *p)
{
    return (p->has_next ? p->next.when_ms : p->length_ms) * INT64_C(1000);
}

/* Writes the messages whose time has come, at most MESSAGES_MOST. */
static Error write_due(Player *p)
{
    for (int i = 0; i < MESSAGES_MOST; i++) {
        if (!p->has_next && !p->ended) {
            Error e = midifile_next(p->file, &p->next);

            p->has_next = e == OK;
            p->ended = e == ERROR_STREAM_END;
            if (e != OK && !p->ended)
                return e;
        }

        int64_t late = place_of(p) - due_of(p);

        if (!p->has_next || late < 0)
            return OK;
        /* The program didn't run for a while. Without this, all that it missed would sound at once. */
        if (late > LATE_US)
            p->start += late;

        Error e = write_bytes(p, p->next.bytes, p->next.size);

        if (e != OK)
            return e;
        p->has_next = false;
    }
    return OK;
}

/* How long nothing has to be done. 0: something is due already. */
static uint32_t rest_ms(const Player *p)
{
    if (p->paused)
        return LOOK_MS;
    if (!p->has_next && !p->ended)
        return 0;

    int64_t place = place_of(p), until = due_of(p), second = (place / 1000000 + 1) * 1000000;

    if (second < until)
        until = second; /* for the line with the time */
    return until <= place ? 0 : (uint32_t)((until - place + 999) / 1000);
}

static Result play(const char *name, Player *p)
{
    for (;;) {
        Commands commands;
        bool ready;
        Error e = p->paused ? OK : write_due(p);

        show_time(place_ms(p), p->length_ms, 1000, p->paused);
        if (e == OK && p->ended && !p->paused && place_of(p) >= due_of(p))
            return PLAYED;
        if (e == OK)
            e = terminal_wait(NULL, rest_ms(p), &commands, &ready);
        if (e == OK && commands.go == GO_QUIT)
            return QUIT;
        if (e == OK && commands.go == GO_NEXT)
            return PLAYED;
        if (e == OK && commands.change_pause)
            e = change_pause(p);
        if (e == OK && commands.jumps != 0)
            e = jump(p, commands.jumps);
        if (e != OK) {
            show_error(name, e);
            return FAILED;
        }
    }
}

Result play_notes(const char *name, MidiFile *file, const MidiFileInfo *info)
{
    Player p = { .file = file, .length_ms = info->length_ms };
    Error e = res2h_stream_open("/dev/audio/midi", OPEN_WRITE, &p.stream, 0);
    Result result = e == ERROR_TOO_MANY_OPEN ? NO_STREAM : FAILED;

    if (e == OK) {
        char about[64];

        write_about_notes(about, sizeof about, info);
        show_about(name, about);
        p.start = time_now();
        result = play(name, &p);
        end_time();
        res2h_stream_close(p.stream); /* lets the notes fade */
    } else if (result == NO_STREAM) {
        show_no_stream();
    } else {
        show_error(name, e);
    }
    midifile_close(file);
    return result;
}
