/* The PC's speakers, through SDL. sound.c calls all but speaker_init with its lock held. Never
 * after a kernel crash: a frozen thread may hold a lock of SDL's audio. */
#include <SDL3/SDL.h>

#include "log.h"
#include "pc.h"

#define RATE 48000
#define BYTES_PER_MS (RATE / 1000 * (int)sizeof(int16_t))
/* What waits in SDL before the first piece, so that a piece a little late isn't heard. */
#define RESERVE_MS 30
#define QUEUE_MAX_MS 100

static SDL_AudioStream *stream; /* NULL: no speakers */

void speaker_init(void)
{
    const SDL_AudioSpec format = { SDL_AUDIO_S16, 1, RATE };

    if (SDL_InitSubSystem(SDL_INIT_AUDIO))
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &format, NULL,
                                           NULL);
    if (!stream)
        log_error("sound", "the PC's speakers can't be used: %s", SDL_GetError());
}

static void put_reserve(void)
{
    static const int16_t silence[RATE / 1000 * RESERVE_MS];

    SDL_PutAudioStreamData(stream, silence, sizeof silence);
}

void speaker_start(void)
{
    if (!stream)
        return;
    put_reserve();
    SDL_ResumeAudioStreamDevice(stream);
}

/* The speakers' clock isn't the PC's: slowly the queue empties or grows. */
void speaker_play(const int16_t *samples, unsigned count)
{
    if (!stream)
        return;
    int queued = SDL_GetAudioStreamQueued(stream);
    if (queued > QUEUE_MAX_MS * BYTES_PER_MS)
        return;
    if (queued == 0)
        put_reserve();
    SDL_PutAudioStreamData(stream, samples, (int)(count * sizeof *samples));
}

void speaker_stop(void)
{
    if (!stream)
        return;
    SDL_PauseAudioStreamDevice(stream);
    SDL_ClearAudioStream(stream);
}
