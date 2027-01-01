/* libxm's play.c, unchanged, with our options: see libxm-xm.c. And what we add, which needs its inside. */
#include "xm-config.h"

#include <src/play.c>

#include "libxm-more.h"

uint64_t xm_count_frames(xm_context_t *ctx, uint64_t max)
{
    uint64_t count = 0;

    while (count < max) {
        if (ckd_sub(&ctx->remaining_samples_in_tick, ctx->remaining_samples_in_tick, TICK_SUBSAMPLES))
            xm_tick(ctx);
        if (LOOP_COUNT(ctx) > 0)
            break; /* this frame was the first of the repetition */
        count++;
    }
    return count;
}

void xm_change_sample_rate(xm_context_t *ctx, uint16_t rate)
{
    uint16_t old = CURRENT_SAMPLE_RATE(ctx);

    ctx->remaining_samples_in_tick = (uint32_t)((uint64_t)ctx->remaining_samples_in_tick * rate / old);
    for (uint8_t i = 0; i < NUM_CHANNELS(&ctx->module); i++)
        ctx->channels[i].step = (uint32_t)((uint64_t)ctx->channels[i].step * old / rate);
    xm_set_sample_rate(ctx, rate);
}
