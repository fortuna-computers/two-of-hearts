/* The shell's own commands: the table, and running one. See shell.h. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "shell.h"

static const OwnCommand commands[] = {
    { "cat", "[-f] [PATH...]", "shows what is in files and streams", command_cat, false },
    { "cd", "[PATH]", "goes to a folder, or home", command_cd, true },
    { "cp", "[-f] FROM... TO", "copies files and folders", command_cp, false },
    { "dbget", "PATH [KEY]", "shows a database, or a value of it", command_dbget, false },
    { "dbremove", "PATH KEY...", "removes values of a database", command_dbremove, false },
    { "dbset", "PATH KEY VALUE", "changes or creates a value of a database", command_dbset, false },
    { "echo", "[WORDS...]", "writes the words", command_echo, false },
    { "edit", "PATH", "opens the editor, for a file or database", command_edit, false },
    { "env", "[NAME [VALUE] | -d NAME]", "shows, changes or removes variables", command_env, true },
    { "exit", "[RESULT]", "ends the shell", command_exit, true },
    { "help", "[NAME]", "lists the commands, or says how one is used", command_help, true },
    { "kill", "NUMBER...", "stops programs", command_kill, false },
    { "ls", "[PATH...]", "shows what is in a folder", command_ls, false },
    { "mkdir", "PATH...", "creates folders", command_mkdir, false },
    { "more", "[PATH]", "shows a long text, to move in it", command_more, false },
    { "mv", "[-f] FROM... TO", "moves or renames files and folders", command_mv, false },
    { "ps", "[NUMBER]", "lists the programs, or shows one", command_ps, false },
    { "rm", "[-f] PATH...", "removes files, links and empty folders", command_rm, false },
    { "write", "PATH TEXT", "adds a line to a file, or sends a text to a stream", command_write, false },
};

const OwnCommand *command_at(int position)
{
    return position < (int)(sizeof commands / sizeof *commands) ? &commands[position] : NULL;
}

const OwnCommand *command_find(const char *name)
{
    const OwnCommand *command;

    for (int i = 0; (command = command_at(i)); i++)
        if (strcmp(command->name, name) == 0)
            return command;
    return NULL;
}

int command_usage(const char *name)
{
    fprintf(stderr, "usage: %s %s\n", name, command_find(name)->usage);
    return RESULT_USAGE;
}

int command_fail(const char *command, const char *what, const char *why)
{
    fprintf(stderr, "%s: %s: %s\n", command, what, why);
    return RESULT_FAILED;
}

int command_run(const OwnCommand *command, int count, char **args)
{
    int result = command->run(count, args);

    /* As when a disk is full. */
    if (fflush(stdout) != 0 || ferror(stdout)) {
        if (errno != EPIPE) /* who read it had enough */
            fprintf(stderr, "%s: %s\n", command->name, strerror(errno));
        clearerr(stdout);
        if (result == 0)
            result = RESULT_FAILED;
    }
    return result;
}
