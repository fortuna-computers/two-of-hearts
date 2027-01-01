/* Playing samples, what audiofile reads. See play.h.
 *
 * The kernel holds up to 200 ms that were written and not heard yet, and doesn't say how much: it is counted here,
 * with the clock. */
#include "base2h/base2h.h"
#include "play.h"
#include "res2h/res2h.h"

#define PIECES_PER_SECOND 50
#define PIECE_US (1000000 / PIECES_PER_SECOND)
#define FIRST_PIECES 5 /* in one write, when nothing is left: the speaker takes the first 20 ms at once */
#define HELD_US 200000
#define RATE_MOST 48000
#define LOOK_MS 250 /* at least so often */

typedef struct {
    AudioFile *file;
    const AudioInfo *info;
    B2hSound *sound;
    uint32_t start;  /* the frame of the last jump */
    uint32_t read;   /* frames since then */
    int64_t dry_at;  /* when all that was written has been heard */
    bool paused;
    bool ended;      /* nothing is left to read */
} Player;

static int64_t left_us(const Player *p)
{
    int64_t left = p->dry_at - time_now();

    return left > 0 ? left : 0;
}

/* The frame that is heard now. */
static uint32_t place_of(const Player *p)
{
    int64_t place = (int64_t)p->start + p->read - left_us(p) * p->info->rate / 1000000;

    return place > 0 ? (uint32_t)place : 0;
}

static Error write_piece(Player *p)
{
    static int16_t samples[RATE_MOST / PIECES_PER_SECOND * FIRST_PIECES * 2];
    const size_t channels = (size_t)p->info->channels;
    size_t wanted = p->info->rate / PIECES_PER_SECOND * (left_us(p) < PIECE_US ? FIRST_PIECES : 1), count = 0;
    Error e = OK;

    while (count < wanted && !p->ended) {
        size_t got = 0;

        e = af_read(p->file, samples + count * channels, wanted - count, &got);
        if (e == ERROR_STREAM_END)
            p->ended = true;
        else if (e != OK)
            return e;
        count += got;
    }
    if (count == 0)
        return OK;
    e = b2h_sound_write(p->sound, samples, count * channels * sizeof samples[0], FOREVER);
    if (e != OK)
        return e;

    int64_t now = time_now();

    p->read += (uint32_t)count;
    p->dry_at = (p->dry_at > now ? p->dry_at : now) + (int64_t)count * 1000000 / p->info->rate;
    if (p->dry_at > now + HELD_US)
        p->dry_at = now + HELD_US;
    return OK;
}

static Error jump(Player *p, int jumps)
{
    Error e = af_seek(p->file, jump_target(place_of(p), jumps, p->info->rate, p->info->frames));

    p->start = af_tell(p->file);
    p->read = 0;
    p->ended = false;
    return e;
}

/* Until what the kernel holds was heard, so that the next file doesn't begin over it. */
static Result play_out(Player *p)
{
    Commands commands;
    bool ready;
    int64_t left;

    while ((left = left_us(p)) > 0)
        if (terminal_wait(NULL, (uint32_t)(left / 1000 + 1), &commands, &ready) != OK || commands.go == GO_QUIT)
            return QUIT;
    return PLAYED;
}

static Result play(const char *name, Player *p)
{
    for (;;) {
        Commands commands;
        bool ready;
        uint32_t limit = LOOK_MS;

        show_time(place_of(p), p->info->frames, p->info->rate, p->paused);
        if (p->ended && !p->paused) {
            int64_t left = left_us(p);

            if (left == 0)
                return PLAYED;
            limit = (uint32_t)(left / 1000 + 1);
        }

        Error e = terminal_wait(p->paused || p->ended ? NULL : b2h_sound_handle(p->sound), limit, &commands, &ready);

        if (commands.go == GO_QUIT)
            return QUIT;
        if (commands.go == GO_NEXT)
            return play_out(p);
        if (commands.change_pause)
            p->paused = !p->paused;
        if (e == OK && commands.jumps != 0)
            e = jump(p, commands.jumps);
        if (e == OK && ready && !p->paused)
            e = write_piece(p);
        if (e != OK) {
            show_error(name, e);
            return FAILED;
        }
    }
}

Result play_samples(const char *name, AudioFile *file, const AudioInfo *info)
{
    Player p = { .file = file, .info = info };
    Error e = b2h_sound_open((int)info->rate, info->channels, 16, &p.sound);
    Result result = e == ERROR_TOO_MANY_OPEN ? NO_STREAM : FAILED;

    if (e == OK) {
        char about[96];

        write_about(about, sizeof about, info);
        show_about(name, about);
        result = play(name, &p);
        end_time();
        b2h_sound_close(p.sound);
    } else if (result == NO_STREAM) {
        show_no_stream();
    } else {
        show_error(name, e);
    }
    af_close(file);
    return result;
}
