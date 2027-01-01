# The libraries of /rom/lib, and the files that each is made of, the same on both platforms. The Makefile includes it.
# How they are built: doc/internals/c-library.md.

LIBRARY_NAMES := res2h.1

MUSL := third_party/musl

# What goes in every library.
LIBRARY_SHARED := library/shared/gate.c library/shared/mark.c

res2h.1_FILES := $(LIBRARY_SHARED) \
    $(addprefix $(MUSL)/src/string/,bcmp.c bcopy.c bzero.c explicit_bzero.c index.c memccpy.c memchr.c memcmp.c \
        memcpy.c memmem.c memmove.c mempcpy.c memrchr.c memset.c rindex.c stpcpy.c stpncpy.c strcasecmp.c \
        strcasestr.c strcat.c strchr.c strchrnul.c strcmp.c strcpy.c strcspn.c strerror_r.c strlcat.c strlcpy.c \
        strlen.c strncasecmp.c strncat.c strncmp.c strncpy.c strnlen.c strpbrk.c strrchr.c strsep.c strsignal.c \
        strspn.c strstr.c strtok.c strtok_r.c strverscmp.c swab.c) \
    $(addprefix $(MUSL)/src/ctype/,__ctype_b_loc.c __ctype_get_mb_cur_max.c __ctype_tolower_loc.c \
        __ctype_toupper_loc.c isalnum.c isalpha.c isascii.c isblank.c iscntrl.c isdigit.c isgraph.c islower.c \
        isprint.c ispunct.c isspace.c isupper.c isxdigit.c toascii.c tolower.c toupper.c) \
    $(MUSL)/src/errno/strerror.c library/c/errno.c \
    $(MUSL)/src/locale/__lctrans.c $(MUSL)/src/locale/c_locale.c \
    $(addprefix $(MUSL)/src/exit/,atexit.c at_quick_exit.c quick_exit.c) \
    library/c/adapted/exit.c library/c/adapted/_Exit.c library/c/lock.c library/c/no-malloc.c
