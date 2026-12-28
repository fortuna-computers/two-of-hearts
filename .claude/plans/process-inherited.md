# Inherited resources (7.8b2)

Goal: a program starts with what its parent chose already open, each by a label: `input`, `output`, `error` and any other. After 7.8b1.

Decisions: `modules/kernel/process.md` "Inherited resources are a label and something open (7.8b)"; DECISIONS "What is handed over has a name (7.8)" (the three standard labels), "A new program receives only what its parent gives it".

## How

- `process_start` takes `resources`: for each, the label copied (1 to 31 bytes of UTF-8, `ERROR_BAD_REQUEST` otherwise, or if repeated) and the handle's `Shared` with one more user. All are held before the program is loaded, so another thread that closes one meanwhile does no harm. If the start fails, they are let go.
- `HANDLE_KEYS` can't be inherited: `ERROR_BAD_REQUEST`. At most 1,000 resources.
- The child: a list of label and handle, in the `Process`, filled before its first instruction.
- `CALL_GET_INHERITED`: type, label, address of the handle. Missing: `ERROR_NOT_FOUND`; another type: `ERROR_WRONG_TYPE`. Asking twice gives the same handle; after the child closed it: `ERROR_NOT_FOUND`.
- In the programs' library: `get_inherited_stream`, `get_inherited_block`, `get_inherited_database`, over that one call, and the macro `HANDLE(x)`.
- Shared means one position, one set of flags and, for a database, the same changes not flushed. The parent's close doesn't close the child's.
- A pipe's end counts by its `Stream`, which closes with its last user: so it ends when the parent has closed its own and the child has ended.
- For the kernel (`process_start_from`): the parent's number says whose handles they are. With parent 0, `resource_count` must be 0. The emulator's `--program` therefore inherits nothing yet.

## Tests

`test/kernel/process-inherited.c`, on both. Streams come from the test's module; pipes if 7.5b3 is done:

- The child writes to `output` what the parent then reads; and after the parent closed its own.
- `(date; ls) > out.txt`: two children one after the other on the same file, if 7.5b2 is done: the second goes on where the first stopped.
- `a | b`, with 1 MB: `b` ends when `a` does. The parent that forgets to close: `b` goes on waiting until it does.
- Each error above; the parent closes in another thread during the start (100 rounds); a start that fails leaves no user behind.
- A grandchild gets what the child got. A child that crashes with a shared stream: the parent's goes on.

## Documents

`process.md`: "What a program inherits", with the shell's `ls > list.txt` as the example and the warning about pipes. `calls.md`. Code map.
