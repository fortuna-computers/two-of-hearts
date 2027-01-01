/* base2h: the error that the kernel wrote in words, as in `error` of a connection's `settings`. */
#ifndef BASE2H_ERROR_WORDS_H
#define BASE2H_ERROR_WORDS_H

#include "error.h"

/* ERROR_GONE: no error has these words. */
Error error_from_words(const char *words);

#endif
