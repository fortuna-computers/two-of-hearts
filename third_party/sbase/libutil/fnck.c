/* See LICENSE file for copyright and license details. */
#include <sys/stat.h>

#include "../util.h"

/* Two of Hearts: not in fnck, which is on the stack once for each level of folders of cp, with these two. */
static int __attribute__((noinline))
samefile(const char *a, const char *b)
{
	struct stat sta, stb;

	return !stat(a, &sta)
	    && !stat(b, &stb)
	    && sta.st_dev == stb.st_dev
	    && sta.st_ino == stb.st_ino;
}

void
fnck(const char *a, const char *b,
     int (*fn)(const char *, const char *, int), int depth)
{
	if (samefile(a, b)) {
		weprintf("%s -> %s: same file\n", a, b);
		return;
	}

	if (fn(a, b, depth) < 0)
		eprintf("%s -> %s:", a, b);
}
