/* What libxm lacks for our reader, in libxm-play.c. Hidden: only inside the library. */
#ifndef LIBXM_MORE_H
#define LIBXM_MORE_H

#include <xm.h>

/* Goes through the song as xm_generate_samples does, without mixing, until it loops or for `max` frames. Returns the
 * frames before the loop. Rows and loops depend only on the ticks, so this is far faster than playing. */
uint64_t xm_count_frames(xm_context_t *ctx, uint64_t max);

/* As xm_set_sample_rate, in the middle of a song: that one leaves the rest of the tick counted in frames of the old
 * rate, and the song would go on up to 20 ms off. */
void xm_change_sample_rate(xm_context_t *ctx, uint16_t rate);

#endif
