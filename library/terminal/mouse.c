/* The mouse as what xterm would send. Looks inside libvterm, which doesn't say whether the program asked for the mouse:
 * a reset forgets it in silence. */
#include <vterm_internal.h>

#include "inside.h"

enum { WHEEL_UP = 4, WHEEL_DOWN = 5 }; /* libvterm's buttons */

bool mouse_send(VTerm *vterm, int column, int row, const TerminalMouse *event)
{
    static const int buttons[] = { 0, 1, 3, 2 }; /* libvterm's second is the middle one */
    VTermModifier held = keys_modifiers(event->held);

    /* Also when nobody asked: libvterm then sends nothing, but knows what is held when somebody does. */
    vterm_mouse_move(vterm, row, column, held);
    if (event->button >= 1 && event->button <= 3)
        vterm_mouse_button(vterm, buttons[event->button], event->pressed, held);
    if (event->wheel)
        vterm_mouse_button(vterm, event->wheel > 0 ? WHEEL_UP : WHEEL_DOWN, true, held);
    return vterm_obtain_state(vterm)->mouse_flags != 0;
}
