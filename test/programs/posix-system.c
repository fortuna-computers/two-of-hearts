/* system and popen of posix.1, compared with Linux, whose shell is a real one; ours is posix-sh.c, in the tests' image
 * of /rom. The board's image has none yet, so there only the letter 'n' runs: what happens without it. */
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
    SAY_OURS("a  b|", "%s", text_of("out")); /* a real shell takes one of the spaces away */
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

static int compare(void)
{
    compare_begin();
    commands();
    pipes();
    return compare_end();
}

#ifndef ON_LINUX
static int without_shell(void)
{
    if (access("/bin/sh", F_OK) == 0)
        return 0;
    MUST(system(NULL) == 0 && strcmp(status_text(system("exit 0")), "result 127") == 0);
    MUST(popen("exit 0", "r") == NULL && errno == ENOENT && popen("exit 0", "w") == NULL && dup(0) == 3);
    return 0;
}
#endif

int main(int count, char **args)
{
#ifndef ON_LINUX
    if (count > 1 && args[1][0] == 'n')
        return without_shell();
#endif
    (void)count;
    (void)args;
    return compare();
}
