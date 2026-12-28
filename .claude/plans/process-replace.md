# `process_replace` (7.8e2)

Goal: a program turns into another, with the same number and parent. After 7.8c1 and 7.8d2.

Decisions: `modules/kernel/posix.md` "2. Turning into another program"; DECISIONS "The small choices of `process` (7.8)".

## How

1. As `process_start` until the new program is loaded and its inherited resources are held: any error is returned, and the old program goes on as if nothing had happened. Both are in memory for a moment.
2. From here on it can't fail. The other threads are ended, and waited for. Another `process_replace` or an end that came first wins.
3. The old program's locks and handles go as if it had finished (databases saved; an error goes to the log). Its pieces of memory, its blocks and its `Code` too.
4. `signals`: what is waiting there stays; "not opened" again. A "stop" that is waiting then ends the new program: look at the queue when it is put back.
5. The main thread runs the new `Code`. If another thread made the call, the main one is taken out of the old program and does it. So `run_process` becomes a loop: `code_run`, and if the process has a next program, once more. The thread's `stopping` must be clean before the second `code_run`.

What stays: number, parent, children, registered names, `settings`, `ends_with_parent` (the description's is ignored), the user's pause. What changes: `name`, `path`, arguments, `env`, `folder`. `cpu` goes on. The parent hears nothing.

## Tests

`test/kernel/process-replace.c`, on both: number, parent and children are the same; the new one gets its arguments and inherited resources, and nothing else; each error of the start leaves the old one running, with its handles; from another thread; with threads that wait, calculate and hold locks; ended, paused and "stop" at each step; 1,000 replacements in a row without a leak; the last one's result reaches the parent.

## Documents

`calls.md`, `process.md`. Code map.
