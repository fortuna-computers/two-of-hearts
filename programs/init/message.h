/* What init says by itself: a line on the screen and in the log. */
#ifndef INIT_MESSAGE_H
#define INIT_MESSAGE_H

/* Below the cursor, in the text mode, which it turns on. Without a screen only the log has it. */
void message_write(const char *text);

/* Turns the text mode off: the picture shows again. */
void message_hide(void);

#endif
