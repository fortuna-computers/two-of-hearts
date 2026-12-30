/* The list of the layouts. The files beside this one are from the Fortuna Graphics Card. */
#include "input/layout.h"

extern const KeyLayout layout_us, layout_us_intl, layout_br, layout_gb, layout_de, layout_fr,
    layout_es, layout_it, layout_pt;

/* Not a table: one of pointers takes memory on the PC, where test-small counts it. */
const KeyLayout *layout_at(size_t index)
{
    switch (index) {
    case 0: return &layout_us;
    case 1: return &layout_us_intl;
    case 2: return &layout_br;
    case 3: return &layout_gb;
    case 4: return &layout_de;
    case 5: return &layout_fr;
    case 6: return &layout_es;
    case 7: return &layout_it;
    case 8: return &layout_pt;
    default: return NULL;
    }
}
