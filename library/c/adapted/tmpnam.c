/* musl's src/stdio/tmpnam.c. Changed: base2h says whether the name is free. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../../base2h/folder.h"

#define MAXTRIES 100

char *tmpnam(char *buf)
{
	static char internal[L_tmpnam];
	char s[] = "/tmp/tmpnam_XXXXXX";
	B2hFileInfo info;
	int try;
	for (try=0; try<MAXTRIES; try++) {
		__randname(s+12);
		if (b2h_file_info(s, &info) == ERROR_FILE_NOT_FOUND)
			return strcpy(buf ? buf : internal, s);
	}
	return 0;
}
