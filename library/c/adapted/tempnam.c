/* musl's src/stdio/tempnam.c. Changed: base2h says whether the name is free, and the longest path is the kernel's. */
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include "../../base2h/folder.h"
#include "../../base2h/program.h"
#include "folder-key.h"

#define MAXTRIES 100

static int is_free(const char *path)
{
	B2hFileInfo info;
	char full[FOLDER_PATH_SIZE];

	return b2h_program_full_path(path, full, sizeof full) == OK &&
		b2h_file_info(full, &info) == ERROR_FILE_NOT_FOUND;
}

char *tempnam(const char *dir, const char *pfx)
{
	char s[FOLDER_PATH_SIZE];
	size_t l, dl, pl;
	int try;

	if (!dir) dir = P_tmpdir;
	if (!pfx) pfx = "temp";

	dl = strlen(dir);
	pl = strlen(pfx);
	l = dl + 1 + pl + 1 + 6;

	if (l >= sizeof s) {
		errno = ENAMETOOLONG;
		return 0;
	}

	memcpy(s, dir, dl);
	s[dl] = '/';
	memcpy(s+dl+1, pfx, pl);
	s[dl+1+pl] = '_';
	s[l] = 0;

	for (try=0; try<MAXTRIES; try++) {
		__randname(s+l-6);
		if (is_free(s)) return strdup(s);
	}
	return 0;
}
