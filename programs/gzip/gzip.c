/* gzip and gunzip, one program: it compresses, and as gunzip, or with -d, takes out. Full description: doc/user/tools.md.
 * The work is zlib's (third_party/zlib). From Ace of Clubs. */
#include <errno.h>
#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <zlib.h>

#define BUFFER_SIZE 16384

static const char *program; /* the name it was started with */
static bool take_out, to_output, force, keep;
static char level = '6';
static char buffer[BUFFER_SIZE];

/* The file being written. A signal that ends the program removes it. */
static char piece[PATH_MAX];
static volatile sig_atomic_t has_piece;

static bool fail(const char *name, const char *why)
{
    fprintf(stderr, "%s: %s: %s\n", program, name, why);
    return false;
}

static void remove_piece(int number)
{
    if (has_piece)
        unlink(piece);
    signal(number, SIG_DFL);
    raise(number);
}

/* One that the parent wants ignored, as nohup does, stays so. */
static void listen_to(int number)
{
    if (signal(number, remove_piece) == SIG_IGN)
        signal(number, SIG_IGN);
}

static bool write_all(int file, const char *data, size_t size)
{
    while (size > 0) {
        const ssize_t written = write(file, data, size);

        if (written < 0)
            return false;
        data += written;
        size -= written;
    }
    return true;
}

/* What went wrong, without the "<fd:5>: " that zlib puts before it. */
static const char *explain(gzFile file)
{
    const int error = errno;
    int code;
    const char *const text = gzerror(file, &code), *const after = strstr(text, ">: ");

    if (code == Z_ERRNO)
        return strerror(error);
    return after ? after + 3 : text;
}

/* Puts the name of the file to write in piece. */
static bool name_piece(const char *name)
{
    const size_t size = strlen(name);
    const bool gz = size > 3 && strcmp(name + size - 3, ".gz") == 0;
    const bool tgz = size > 4 && strcmp(name + size - 4, ".tgz") == 0;
    int needed;

    if (take_out && !gz && !tgz)
        return fail(name, "the name doesn't end with .gz or .tgz");
    if (!take_out && (gz || tgz))
        return fail(name, "is already compressed, by its name");
    if (!take_out)
        needed = snprintf(piece, sizeof piece, "%s.gz", name);
    else if (gz)
        needed = snprintf(piece, sizeof piece, "%.*s", (int)size - 3, name);
    else
        needed = snprintf(piece, sizeof piece, "%.*s.tar", (int)size - 4, name);
    return needed < (int)sizeof piece || fail(name, strerror(ENAMETOOLONG));
}

static bool expand(gzFile packed, int out, const char *name)
{
    int got = gzread(packed, buffer, sizeof buffer), code;

    /* zlib gives what isn't compressed as it is. */
    if (got >= 0 && gzdirect(packed) && !(force && to_output))
        return fail(name, "isn't a file of gzip");
    for (; got > 0; got = gzread(packed, buffer, sizeof buffer))
        if (!write_all(out, buffer, got))
            return fail(name, strerror(errno));
    /* A file that was cut is no error of gzread. */
    gzerror(packed, &code);
    return (got == 0 && code == Z_OK) || fail(name, explain(packed));
}

static bool compress_all(int in, gzFile packed, const char *name)
{
    ssize_t got;

    while ((got = read(in, buffer, sizeof buffer)) > 0)
        if (gzwrite(packed, buffer, got) != got)
            return fail(name, explain(packed));
    return got == 0 || fail(name, strerror(errno));
}

/* From in to out, which stay open. */
static bool convert(int in, int out, const char *name)
{
    const char mode[] = {take_out ? 'r' : 'w', level, '\0'};
    const int copy = dup(take_out ? in : out); /* zlib closes the one that it gets */

    if (copy < 0)
        return fail(name, strerror(errno));

    gzFile packed = gzdopen(copy, mode);

    if (!packed) {
        close(copy);
        return fail(name, strerror(ENOMEM));
    }

    const bool good = take_out ? expand(packed, out, name) : compress_all(in, packed, name);

    errno = 0;
    /* When compressing, this writes the rest. */
    if (gzclose(packed) != Z_OK && good)
        return fail(name, errno ? strerror(errno) : "can't be written");
    return good;
}

static bool convert_to_output(int in, const char *name)
{
    if (!take_out && !force && isatty(STDOUT_FILENO)) {
        fprintf(stderr, "%s: compressed data isn't written to a terminal without -f\n", program);
        return false;
    }
    return convert(in, STDOUT_FILENO, name);
}

/* Writes the file piece, with the date and the marks of the old one. */
static bool convert_to_piece(int in, const char *name, const struct stat *old)
{
    const struct timespec dates[2] = {old->st_atim, old->st_mtim};
    const int out = open(piece, O_WRONLY | O_CREAT | (force ? O_TRUNC : O_EXCL), 0666);

    if (out < 0)
        return fail(piece, strerror(errno));
    has_piece = true;

    bool good = convert(in, out, name);

    if (close(out) < 0 && good)
        good = fail(piece, strerror(errno));
    if (good && (utimensat(AT_FDCWD, piece, dates, 0) < 0 || chmod(piece, old->st_mode & 0777) < 0))
        good = fail(piece, strerror(errno));
    if (!good)
        unlink(piece);
    has_piece = false; /* before the old one goes, or a signal could take both */
    return good;
}

static bool convert_file(const char *name)
{
    struct stat old;
    const int in = open(name, O_RDONLY);

    if (in < 0)
        return fail(name, strerror(errno));

    bool good;

    if (fstat(in, &old) < 0)
        good = fail(name, strerror(errno));
    else if (S_ISDIR(old.st_mode))
        good = fail(name, strerror(EISDIR));
    else if (to_output)
        good = convert_to_output(in, name);
    else
        good = name_piece(name) && convert_to_piece(in, name, &old);
    close(in);
    if (good && !to_output && !keep && unlink(name) < 0)
        good = fail(name, strerror(errno));
    return good;
}

int main(int count, char **args)
{
    bool good = true;
    int option;

    program = basename(args[0]);
    take_out = strcmp(program, "gunzip") == 0;
    while ((option = getopt(count, args, "cdfk123456789")) != -1)
        switch (option) {
        case 'c': to_output = true; break;
        case 'd': take_out = true; break;
        case 'f': force = true; break;
        case 'k': keep = true; break;
        case '?':
            fprintf(stderr, "usage: %s [-cdfk] [-1...-9] [FILE...]\n", program);
            return 1;
        default: level = option;
        }

    listen_to(SIGINT);
    listen_to(SIGTERM);
    listen_to(SIGHUP);

    if (optind == count)
        good = convert_to_output(STDIN_FILENO, "input");
    for (int i = optind; i < count; i++) {
        const bool input = strcmp(args[i], "-") == 0;

        good = (input ? convert_to_output(STDIN_FILENO, "input") : convert_file(args[i])) && good;
    }
    return good ? 0 : 1;
}
