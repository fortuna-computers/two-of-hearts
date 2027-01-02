/* system and popen of posix.1, and scripts, with our /bin/sh (programs/sh), compared with Linux and its own. `echo` and
 * `cat` are posix-echo.c and posix-cat.c: in the tests' image of /rom, or for the board in /tmp/bin. */
#ifndef ON_LINUX
#include "posix-system-linux.h"
#define ITSELF "/tmp/posix-system.prog"
#endif
#include "posix-compare.h"
#include "posix-children.h"

static const char *line_from(FILE *file)
{
    static char line[200];

    if (!fgets(line, sizeof line, file))
        return "nothing";
    line[strcspn(line, "\n")] = '\0';
    return line;
}

static void commands(void)
{
    SAY("is there a shell: %d", system(NULL) != 0);
    SAY("exit 0: %s", status_text(system("exit 0")));
    SAY("exit 42: %s", status_text(system("exit 42")));

    /* The output is this program's. */
    const int old = dup(1), file = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(dup2(file, 1) == 1);
    SAY("echo: %s", status_text(system("echo a  b")));
    MUST(dup2(old, 1) == 1 && close(old) == 0 && close(file) == 0);
    SAY("%s", text_of("out"));
    MUST(unlink("out") == 0);
    CALL(wait(NULL));
}

static void pipes(void)
{
    FILE *file = popen("echo from the shell", "r");

    MUST(file);
    SAY("read: %s", line_from(file));
    SAY("read: %s", line_from(file));
    SAY("its end: %s", status_text(pclose(file)));
    file = popen("exit 9", "re");
    MUST(file && fcntl(fileno(file), F_GETFD) == FD_CLOEXEC);
    SAY("its end: %s", status_text(pclose(file)));

    const int old = dup(1), out = open("out", O_WRONLY | O_CREAT | O_TRUNC, 0644);

    MUST(dup2(out, 1) == 1 && close(out) == 0);
    file = popen("cat", "w");
    MUST(file && fprintf(file, "to the %s\n", "shell") > 0);
    SAY("written: %s", status_text(pclose(file)));
    MUST(dup2(old, 1) == 1 && close(old) == 0);
    SAY("written: %s", text_of("out"));
    MUST(unlink("out") == 0);

    /* Two at once: the second doesn't keep the input of the first open. */
    FILE *first = popen("cat", "w"), *second = popen("cat", "w");

    MUST(first && second);
    SAY("the first: %s", status_text(pclose(first)));
    SAY("the second: %s", status_text(pclose(second)));

    /* With 0 and 1 closed, the pipe gets those numbers. */
    const int kept[2] = { fcntl(0, F_DUPFD_CLOEXEC, 10), fcntl(1, F_DUPFD_CLOEXEC, 10) };

    MUST(close(0) == 0 && close(1) == 0);
    file = popen("echo again", "r");
    MUST(file);
    SAY("without 0 and 1: %s", line_from(file));
    SAY("without 0 and 1: %s", status_text(pclose(file)));
    MUST(dup2(kept[0], 0) == 0 && dup2(kept[1], 1) == 1 && close(kept[0]) == 0 && close(kept[1]) == 0);

    SAY("a mode that isn't one: %d", popen("exit 0", "x") == NULL && errno == EINVAL);
    CALL(wait(NULL));
    SAY("the next number: %d", dup(0));
}

/* The shell as the program of a script, and for a text that names none. */
static void scripts(void)
{
    char *const args[] = { "./text", "a b", "c", NULL };
    const int old = dup(1), out = open("out", O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);

    MUST(dup2(out, 1) == 1 && close(out) == 0);
    make_text("script", "#!/bin/sh\necho $0 $2 $#\nexit 4\necho never\n", 0755);
    SAY("a script: %s", status_text(system("./script 'a b' c")));
    make_text("text", "echo $1 $#\nexit 5\n", 0755);

    const pid_t child = vfork();

    if (child == 0) {
        execvp(args[0], args);
        _exit(99);
    }
    SAY("a text: %s", end_of(child));
    MUST(dup2(old, 1) == 1 && close(old) == 0);
    SAY("written: %s", text_of("out"));
    MUST(unlink("out") == 0 && unlink("script") == 0 && unlink("text") == 0);
}

static int compare(void)
{
#ifndef ON_LINUX
    MUST(setenv("PATH", "/rom/bin:/tmp/bin", 1) == 0);
#endif
    compare_begin();
    commands();
    pipes();
    scripts();
    return compare_end();
}

int main(void)
{
    return compare();
}
