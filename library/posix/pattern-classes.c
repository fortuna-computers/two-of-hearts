/* posix.1: the classes of characters in the patterns of glob, such as [[:digit:]]. Hidden, and only for the hidden copy of
 * musl's fnmatch.c: the real ones, in text.1, have 13 KB of tables. What isn't ASCII counts as a letter without upper
 * and lower case, which is right for most names of files. */
#include "posix.h"

#include <ctype.h>
#include <string.h>
#include <wctype.h>

typedef int Test(int c);

static const struct {
    const char *name;
    Test *test;
    bool others; /* whether what isn't ASCII is in it */
} classes[] = {
    { "alnum", isalnum, true },  { "alpha", isalpha, true },  { "blank", isblank, false }, { "cntrl", iscntrl, false },
    { "digit", isdigit, false }, { "graph", isgraph, true },  { "lower", islower, false }, { "print", isprint, true },
    { "punct", ispunct, false }, { "space", isspace, false }, { "upper", isupper, false }, { "xdigit", isxdigit, false },
};

/* 0: there is none with this name. */
wctype_t wctype(const char *name)
{
    for (size_t i = 0; i < sizeof classes / sizeof classes[0]; i++)
        if (strcmp(name, classes[i].name) == 0)
            return i + 1;
    return 0;
}

int iswctype(wint_t c, wctype_t class)
{
    if (!class)
        return 0;
    return c < 128 ? classes[class - 1].test((int)c) : classes[class - 1].others;
}

/* Only for FNM_CASEFOLD, which glob doesn't use. */
wint_t towupper(wint_t c)
{
    return c < 128 ? (wint_t)toupper((int)c) : c;
}

wint_t towlower(wint_t c)
{
    return c < 128 ? (wint_t)tolower((int)c) : c;
}
