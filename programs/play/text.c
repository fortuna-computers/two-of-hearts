/* What needs no system, and is tested on the PC (test/pc/play-text.c). See play.h. */
#include "play.h"

#include <stdio.h>

#define CTRL_C 3
#define ESCAPE 27

static void do_key(char key, Commands *commands)
{
    switch (key) {
    case ' ':
        commands->change_pause = !commands->change_pause;
        break;
    case 'n':
        commands->go = GO_NEXT;
        break;
    case 'q':
    case CTRL_C:
        commands->go = GO_QUIT;
        break;
    }
}

/* One byte. An arrow is ESC [ C or ESC [ D. */
static void read_key(KeyReader *reader, char byte, Commands *commands)
{
    int state = reader->state;

    reader->state = KEYS_PLAIN;
    if (state == KEYS_BRACKET)
        commands->jumps += byte == 'C' ? 1 : byte == 'D' ? -1 : 0;
    else if (state == KEYS_ESCAPE && byte == '[')
        reader->state = KEYS_BRACKET;
    else if (state == KEYS_PLAIN && byte == ESCAPE)
        reader->state = KEYS_ESCAPE;
    else if (state == KEYS_PLAIN)
        do_key(byte, commands);
}

void read_keys(KeyReader *reader, const char *bytes, size_t size, Commands *commands)
{
    for (size_t i = 0; i < size && commands->go != GO_QUIT; i++)
        read_key(reader, bytes[i], commands);
}

void write_time(char *to, size_t size, uint32_t units, uint32_t per_second)
{
    unsigned s = per_second ? units / per_second : 0;

    if (s >= 3600)
        snprintf(to, size, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    else
        snprintf(to, size, "%u:%02u", s / 60, s % 60);
}

static const char *plural(int count)
{
    return count == 1 ? "" : "s";
}

void write_about(char *to, size_t size, const AudioInfo *info)
{
    char format[24], channels[24], length[16];

    write_time(length, sizeof length, info->frames, info->rate);
    if (info->type == AUDIOFILE_MOD || info->type == AUDIOFILE_XM) {
        /* The rate and the two channels aren't the file's, but those of who mixes it. */
        snprintf(to, size, "%s, %d channel%s, %s", info->type == AUDIOFILE_XM ? "XM" : "MOD", info->module_channels,
                 plural(info->module_channels), length);
        return;
    }
    if (info->type == AUDIOFILE_MP3)
        snprintf(format, sizeof format, "MP3 %d kbps", info->kbps);
    else if (info->file_float)
        snprintf(format, sizeof format, "float");
    else
        snprintf(format, sizeof format, "%d-bit", info->file_bits);
    if (info->file_channels == 1)
        snprintf(channels, sizeof channels, "mono");
    else if (info->file_channels == 2)
        snprintf(channels, sizeof channels, "stereo");
    else
        snprintf(channels, sizeof channels, "%d channels", info->file_channels);
    snprintf(to, size, "%u Hz, %s, %s, %s%s", (unsigned)info->rate, format, channels, info->exact ? "" : "~", length);
}

void write_about_notes(char *to, size_t size, const MidiFileInfo *info)
{
    char length[16];

    write_time(length, sizeof length, info->length_ms, 1000);
    snprintf(to, size, "MIDI, %d track%s, %s", info->tracks, plural(info->tracks), length);
}

uint32_t jump_target(uint32_t place, int jumps, uint32_t per_second, uint32_t length)
{
    int64_t to = place + (int64_t)jumps * JUMP_SECONDS * per_second;

    return to < 0 ? 0 : to > length ? length : (uint32_t)to;
}
