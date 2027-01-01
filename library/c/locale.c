/* The one locale, "C.UTF-8", under each of its names. What depends on it is musl's: langinfo.c, localeconv.c,
 * strcoll.c and strxfrm.c. */
#define _GNU_SOURCE
#include <errno.h>
#include <locale.h>
#include <stdbool.h>
#include <string.h>

extern const struct __locale_struct __c_dot_utf8_locale; /* of musl's c_locale.c, in res2h.1 */
#define THE_LOCALE ((locale_t)&__c_dot_utf8_locale)

static bool is_known(const char *name)
{
    return !*name || strcmp(name, "C") == 0 || strcmp(name, "POSIX") == 0 || strcmp(name, "C.UTF-8") == 0;
}

char *setlocale(int category, const char *name)
{
    if (category < 0 || category > LC_ALL || (name && !is_known(name)))
        return NULL;
    return (char *)"C.UTF-8";
}

locale_t newlocale(int mask, const char *name, locale_t base)
{
    (void)mask;
    (void)base;
    if (name && is_known(name))
        return THE_LOCALE;
    errno = name ? ENOENT : EINVAL;
    return NULL;
}

locale_t duplocale(locale_t locale)
{
    (void)locale;
    return THE_LOCALE;
}

void freelocale(locale_t locale)
{
    (void)locale; /* there is nothing to free */
}

/* NULL only asks. It never gives LC_GLOBAL_LOCALE, so what it gives is right for every function that takes one. */
locale_t uselocale(locale_t locale)
{
    if (!locale || locale == LC_GLOBAL_LOCALE || locale == THE_LOCALE)
        return THE_LOCALE;
    errno = EINVAL;
    return NULL;
}
