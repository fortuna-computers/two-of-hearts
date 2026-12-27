# The module `pc-link` (3.5a2)

Goal: the board's side of the link in the emulator: connections, numbered requests, and the call `introspect`. After 3.2b (`connection.h`), 7.18 (`introspection.h`) and 3.5a1 (`link_read`, `link_write`).

Decisions: `modules/kernel/pc-link.md`; `design.md` "PC link", "The protocol".

## The messages

Little-endian. PC to board:

| Offset | Field | |
|---|---|---|
| 0 | `number` | u32, chosen by the PC; the answer repeats it. Not that of a request still open |
| 4 | `call` | u32: the number of the kernel call, as in `calls.h`. Now only 4, `introspect` |
| 8 | `version` | u32: `introspect`'s first argument |
| 12 | `operation` | u32: its second |
| 16 | | the bytes of the request, an `IntrospectionRequest`, which may be cut after the last text used |

Board to PC: `number` (u32), `error` (u32, an `Error`), then the whole struct of the answer, or nothing with `ERROR_OTHER_VERSION`, an unknown operation, or an unknown call (`ERROR_NOT_SUPPORTED`). Answers come in any order. At most 32 open: one more gets `ERROR_BAD_REQUEST`. A message shorter than 16 bytes is logged and ignored.

`version` and `operation` belong to this call: 3.5c gives the calls for resources their own arguments from offset 8 on.

## Interface

`kernel/pc-link/pc-link.h`:

```c
/* Registers the part. actions: more of them, for the test build; or NULL. Before drivers_start. */
void pc_link_init(const Action *actions);

/* From now on it answers. In the daily build after drivers_start, since only then the list of
 * parts no longer changes. */
void pc_link_start(void);

/* For kshell, while it is open: nothing is read or written. Pause returns when the PC has been
 * told, or after 1 s. Both do nothing before pc_link_start. */
void pc_link_pause(void);
void pc_link_resume(void);
```

In `log.h`: `void log_write_packet(const void *bytes, size_t size);`, which calls `link_write` with the log's lock, so that lines and packets never mix.

## How

Files: `pc-link.c` (the thread, the part, pause), `requests.c` with `requests.h` (the 32 places and the threads that work). `packet.c` and `connection.c` stay free of the kernel.

- **The thread `pc-link`**, high priority, is the only one that touches the `Connection`: the caller's loop of `doc/internals/pc-link.md`. When nothing arrives it sleeps 1 ms if anything came or went in the last 100 ms, else 10 ms, and never more than `connection_wait_ms`. A finished request wakes it.
- **Text from the PC** is keys: Ctrl-\ calls `kshell_ask`; the rest is dropped, as today on the Nano.
- **Four threads `pc-link-work`**, normal priority, 16 KB of stack (an action may start drivers), take requests in order. All memory is taken in `pc_link_init` with `mem_alloc`: tests that look for leaks must not see the link. The bytes for `introspect` are aligned to 8.
- **An answer that finds no room** (`connection_send` false) waits in its place and goes later. A 33rd request is taken from the connection only when its error can be sent.
- **The connection ends or another PC comes** (`id`): requests that didn't start are forgotten; those running go on, and their answers are dropped (each place has the connection's id).
- **Kshell**: `run_session` in `kshell/kshell.c` calls `pc_link_pause` before `cable_open` reads anything, and `pc_link_resume` after `close_all`. A request in progress goes on during the pause.
- **The part `pc-link`**: values `connected`, `requests` (open now), `answered`, `damaged`, `resent`, `missed`, all read-only, copied from the `Connection` by its thread under the part's lock. Action `restart`: the goodbye goes out (at most 1 s), then `kernel_restart`; it never answers.
- Log lines: "PC connected", "PC gone: said goodbye / silent / another version (N)".
- `kernel/main.c`: `pc_link_init(NULL)` before `drivers_start`, `pc_link_start()` after `kshell_init`.
- `kernel_stop` and `kernel_restart` need nothing: the PC sees the socket close, or 5 s of silence.

`KSHELL_OPENS_FROM_CABLE` stays until 3.5b. On the Nano this task changes nothing that runs: `main.c` is common, so leave `pc_link_start` out there with a comment for 3.5b, by the platform's define that already exists for kshell.

## Steps

1. `log_write_packet`; `requests.c`; `pc-link.c`; `main.c`.
2. Kshell's pause.
3. The tests.
4. Documents: `pc-link.md` (the messages, with one request and its answer byte by byte; the reference of `pc-link.h`; it is no longer "only packets"), `kernel-log.md`, `kernel-kshell.md` (the pause), `emulator.md` "The link", `README.md` ("Modules"; the diagram's box loses its dashed border, as `DOCUMENTATION.md` says). The Code map.

## Tests

`test/pc/pc-link.c`, in `PC_TESTS`: starts the kernel as `kernel_main` does, with fake parts besides the emulator's drivers, and is the PC in a thread, with `connection.c` and the socket.
- Going through all the parts and values gives the same as calling `introspect` directly.
- 32 requests at once, one of them an action that waits for the test: the others are answered before it. The 33rd: `ERROR_BAD_REQUEST`.
- Four actions that wait: a fifth request is answered only after one ends; the link stays alive meanwhile (6 s).
- Change and restart of `sound`; another version; unknown operation, call; a message of 15 bytes.
- 1,000 log lines from another thread during 1,000 requests: every line whole, no packet damaged.
- The PC leaves during an action, and another one connects: it doesn't get that answer.
- Ctrl-\ as text opens kshell; the PC is told of the pause; `exit` typed in the socket closes it, and a request sent during the pause is then answered.
- 7 s idle, connected: still open.
- Action `restart`: a goodbye. In `emulator.sh`: the emulator starts again and the socket accepts a new user.

Run `make test`, `make test-threads`, `make test-memory`, `make nano-tests`.

## Left open

- Four threads: 3.5c, with calls that wait for long.
