/* First the struct, then the two lists, then the texts. */
#include "start-memory.h"

#include <string.h>

#include "platform_limits.h"

/* Of a list with its texts, added to size. */
static size_t add_list(size_t size, const char **list)
{
    size += sizeof *list; /* the NULL at the end */
    for (; list && *list && size <= ARGUMENTS_SIZE; list++)
        size += sizeof *list + strlen(*list) + 1;
    return size;
}

size_t start_memory_size(const ProcessArguments *arguments)
{
    size_t size = sizeof(ProcessStart) + strlen(arguments->folder) + 1;

    return add_list(add_list(size, arguments->args), arguments->env);
}

static int count(const char **list)
{
    int n = 0;

    while (list && list[n])
        n++;
    return n;
}

/* Returns where the next text goes. */
static char *write_text(char *to, const char *text)
{
    size_t size = strlen(text) + 1;

    memcpy(to, text, size);
    return to + size;
}

static char *write_list(char **to, char *texts, const char **list, int n)
{
    for (int i = 0; i < n; i++) {
        to[i] = texts;
        texts = write_text(texts, list[i]);
    }
    to[n] = NULL;
    return texts;
}

void start_memory_write(const ProcessArguments *arguments, int number, void *to)
{
    ProcessStart *start = to;
    int arg_count = count(arguments->args), env_count = count(arguments->env);
    char **args = (char **)(start + 1), **env = args + arg_count + 1;
    char *texts = (char *)(env + env_count + 1);

    texts = write_list(args, texts, arguments->args, arg_count);
    texts = write_list(env, texts, arguments->env, env_count);
    *start = (ProcessStart){
        .number = number, .arg_count = arg_count, .args = args, .env = env, .folder = texts
    };
    write_text(texts, arguments->folder);
}
