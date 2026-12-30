/* The calls that copy and move files, each a job of its program while it runs. */
#include "jobs.h"
#include "program-memory.h"

#define PATH_SIZE 1024 /* the longest, with its zero, as in the resolver */

Error process_file_copy(Process *process, const char *from, const char *to, bool replace)
{
    Job *job;
    Error e = job_start(process, "copy", from, to, &job);

    if (e == OK) {
        e = files_copy(from, to, replace, &job->progress);
        job_end(job);
    }
    return error_for_program(e);
}

Error process_file_move(Process *process, const char *from, const char *to, bool replace)
{
    Job *job;
    Error e = job_start(process, "move", from, to, &job);

    if (e == OK) {
        e = files_move(from, to, replace, &job->progress);
        job_end(job);
    }
    return error_for_program(e);
}

static char *copy_file_path_in(ProcessThread *thread, long path, Error *error)
{
    char *copy = copy_text_in(thread, (const char *)path, PATH_SIZE, error);

    if (!copy && *error == ERROR_BAD_REQUEST)
        *error = ERROR_FILE_BAD_NAME;
    return copy;
}

static long with_paths(ProcessThread *thread, const long args[6],
                       Error (*run)(Process *process, const char *from, const char *to, bool replace))
{
    Error e;
    char *to = NULL, *from = copy_file_path_in(thread, args[0], &e);

    if (from)
        to = copy_file_path_in(thread, args[1], &e);
    if (to)
        e = run(thread->process, from, to, args[2] != 0);
    mem_free(from);
    mem_free(to);
    return error_for_program(e);
}

long call_file_copy(ProcessThread *thread, const long args[6])
{
    return with_paths(thread, args, process_file_copy);
}

long call_file_move(ProcessThread *thread, const long args[6])
{
    return with_paths(thread, args, process_file_move);
}
