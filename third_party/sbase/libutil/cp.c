/* See LICENSE file for copyright and license details. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <utime.h>

#include "../fs.h"
#include "../util.h"

int cp_aflag  = 0;
int cp_fflag  = 0;
int cp_iflag  = 0;
int cp_pflag  = 0;
int cp_rflag  = 0;
int cp_vflag  = 0;
int cp_status = 0;
int cp_follow;

/* Two of Hearts: the folder that the first level makes. When it is found again among what is copied, a folder is
 * being copied into itself, which upstream does until the path is too long. */
static dev_t madedev;
static ino_t madeino;

static void __attribute__((noinline))
rememberfolder(const char *path)
{
	struct stat st;

	madeino = 0;
	if (stat(path, &st) == 0) {
		madedev = st.st_dev;
		madeino = st.st_ino;
	}
}

int
cp(const char *s1, const char *s2, int depth)
{
	DIR *dp;
	int f1, f2, flags = 0;
	struct dirent *d;
	struct stat st;
	struct timespec times[2];
	ssize_t r;
	/* Two of Hearts: not on the stack, which has 64 KB for all the levels of folders. */
	char *target, *ns1, *ns2;

	if (cp_follow == 'P' || (cp_follow == 'H' && depth))
		flags |= AT_SYMLINK_NOFOLLOW;

	if (fstatat(AT_FDCWD, s1, &st, flags) < 0) {
		weprintf("stat %s:", s1);
		cp_status = 1;
		return 0;
	}

	if (cp_iflag && access(s2, F_OK) == 0) {
		if (!confirm("overwrite '%s'? ", s2))
			return 0;
	}

	if (cp_vflag)
		printf("%s -> %s\n", s1, s2);

	if (S_ISLNK(st.st_mode)) {
		target = emalloc(PATH_MAX);
		if ((r = readlink(s1, target, PATH_MAX - 1)) >= 0) {
			target[r] = '\0';
			if (cp_fflag && unlink(s2) < 0 && errno != ENOENT) {
				weprintf("unlink %s:", s2);
				cp_status = 1;
				free(target);
				return 0;
			} else if (symlink(target, s2) < 0) {
				weprintf("symlink %s -> %s:", s2, target);
				cp_status = 1;
				free(target);
				return 0;
			}
		}
		free(target);
	} else if (S_ISDIR(st.st_mode)) {
		if (!cp_rflag) {
			weprintf("%s is a directory\n", s1);
			cp_status = 1;
			return 0;
		}
		if (depth && madeino && st.st_ino == madeino && st.st_dev == madedev) {
			weprintf("%s: a folder can't be copied into itself\n", s1);
			cp_status = 1;
			return 0;
		}
		if (!(dp = opendir(s1))) {
			weprintf("opendir %s:", s1);
			cp_status = 1;
			return 0;
		}
		if (mkdir(s2, st.st_mode) < 0 && errno != EEXIST) {
			weprintf("mkdir %s:", s2);
			cp_status = 1;
			closedir(dp);
			return 0;
		}

		if (!depth)
			rememberfolder(s2);

		ns1 = emalloc(PATH_MAX);
		ns2 = emalloc(PATH_MAX);
		while ((d = readdir(dp))) {
			if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, ".."))
				continue;

			estrlcpy(ns1, s1, PATH_MAX);
			if (s1[strlen(s1) - 1] != '/')
				estrlcat(ns1, "/", PATH_MAX);
			estrlcat(ns1, d->d_name, PATH_MAX);

			estrlcpy(ns2, s2, PATH_MAX);
			if (s2[strlen(s2) - 1] != '/')
				estrlcat(ns2, "/", PATH_MAX);
			estrlcat(ns2, d->d_name, PATH_MAX);

			fnck(ns1, ns2, cp, depth + 1);
		}

		free(ns1);
		free(ns2);
		closedir(dp);
	} else if (cp_aflag && (S_ISBLK(st.st_mode) || S_ISCHR(st.st_mode) ||
	           S_ISSOCK(st.st_mode) || S_ISFIFO(st.st_mode))) {
		/* Two of Hearts: there is no mknod. */
		weprintf("%s is a device, a pipe or a socket, and can't be copied\n", s1);
		cp_status = 1;
		return 0;
	} else {
		if ((f1 = open(s1, O_RDONLY)) < 0) {
			weprintf("open %s:", s1);
			cp_status = 1;
			return 0;
		}
		if ((f2 = creat(s2, st.st_mode)) < 0 && cp_fflag) {
			if (unlink(s2) < 0 && errno != ENOENT) {
				weprintf("unlink %s:", s2);
				cp_status = 1;
				close(f1);
				return 0;
			}
			f2 = creat(s2, st.st_mode);
		}
		if (f2 < 0) {
			weprintf("creat %s:", s2);
			cp_status = 1;
			close(f1);
			return 0;
		}
		if (concat(f1, s1, f2, s2) < 0) {
			cp_status = 1;
			close(f1);
			close(f2);
			return 0;
		}

		close(f1);
		close(f2);
	}

	if (cp_aflag || cp_pflag) {
		/* atime and mtime */
		times[0] = st.st_atim;
		times[1] = st.st_mtim;
		if (utimensat(AT_FDCWD, s2, times, AT_SYMLINK_NOFOLLOW) < 0) {
			weprintf("utimensat %s:", s2);
			cp_status = 1;
		}

		/* owner and mode */
		if (!S_ISLNK(st.st_mode)) {
			if (chown(s2, st.st_uid, st.st_gid) < 0) {
				weprintf("chown %s:", s2);
				cp_status = 1;
				st.st_mode &= ~(S_ISUID | S_ISGID);
			}
			if (chmod(s2, st.st_mode) < 0) {
				weprintf("chmod %s:", s2);
				cp_status = 1;
			}
		} else {
			if (lchown(s2, st.st_uid, st.st_gid) < 0) {
				weprintf("lchown %s:", s2);
				cp_status = 1;
				return 0;
			}
		}
	}

	return 0;
}
