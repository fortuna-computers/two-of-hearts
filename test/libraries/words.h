/* words.1, a library that needs numbers.1. */
#ifndef WORDS_H
#define WORDS_H

extern int words_order; /* in which library_entry ran: 2 after this one's, if that of numbers.1 was before */

char words_first_letter(int number); /* of a name of numbers.1 */
int words_next(void); /* numbers_next, asked from here */
int words_which(void); /* what which() is inside this library: 2 */
long words_call(long number, long a); /* calls the kernel */

#endif
