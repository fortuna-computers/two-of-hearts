/* The libraries of test/kernel/process-libraries.c, which the kernel finds by itself: again.1 needs links.1 and
 * base.1, and links.1 needs base.1. */
#ifndef LINKS_H
#define LINKS_H

int base_next(void);     /* 1, 2, 3...: each program has its own count */
int base_add_entry(void); /* the same, for each library_entry */

int links_next(void);    /* base_next, asked from there */
extern int links_entry;  /* in which order its library_entry ran: 2, after that of base.1 */

int again_next(void);
extern int again_entry;  /* 3 */
extern int again_number; /* of the program, as its library_entry learned it */

/* user-test.1, which needs no other, has it, and so has chain.1, which names user-test.1 and base.1 without using
 * them. */
int seven(void);

#endif
