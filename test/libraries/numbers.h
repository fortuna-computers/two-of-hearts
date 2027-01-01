/* numbers.1, a library that needs no other. */
#ifndef NUMBERS_H
#define NUMBERS_H

extern int numbers_value; /* 5 at first */
extern const char *const numbers_names[3]; /* "zero", "one", "two" */
extern int numbers_order; /* in which library_entry ran: 1 after this one's */

int numbers_next(void); /* 1, 2, 3... */
int numbers_get_value(void);
int numbers_apply(int (*function)(int), int number);
int numbers_read(const int *from);

/* words.1 has it too, and there it is 2. */
int which(void);
int numbers_which(void); /* what which() is inside this library */

/* What it has for a thread, and to interrupt one. */
void numbers_add_to(void *count);
void numbers_interrupted(void);
int numbers_interruptions(void);

#endif
