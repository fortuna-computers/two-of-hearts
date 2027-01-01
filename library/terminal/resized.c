/* What libvterm forgets when the size changes, in its own variables: the only place that looks inside them. */
#include <vterm_internal.h>

#include "inside.h"

static int at_most(int value, int most)
{
    return value < most ? value : most;
}

void resized_repair(VTerm *vterm)
{
    VTermState *state = vterm_obtain_state(vterm);

    /* The cursor that a program saved, as vi does before it opens its screen: going back to it would write outside. */
    state->saved.pos.row = at_most(state->saved.pos.row, state->rows - 1);
    state->saved.pos.col = at_most(state->saved.pos.col, state->cols - 1);

    /* The region that scrolls, and that between the margins: if nothing of it is left, the whole screen, as when a
     * program asks for an empty one. Without an end, -1, it goes to the edge. */
    int bottom = state->scrollregion_bottom > -1 ? state->scrollregion_bottom : state->rows;
    int right = state->scrollregion_right > -1 ? state->scrollregion_right : state->cols;

    if (state->scrollregion_top >= bottom) {
        state->scrollregion_top = 0;
        state->scrollregion_bottom = -1;
    }
    if (state->scrollregion_left >= right) {
        state->scrollregion_left = 0;
        state->scrollregion_right = -1;
    }
}
