# Kshell: `read`, `hexdump`, `write` (4.3c)

Goal: to see and add to what is at a path. After 4.3a and 7.5c3 (databases as text).

Decisions: `modules/kernel/kshell.md` "The commands on resources (4.3)"; DECISIONS "`read` is for text, `hexdump` for bytes", "Kshell doesn't show a stream live".

## Commands (`kshell/commands-contents.c`)

All with a time limit of 0: nothing waits for a program, which is paused. Pieces of 4 KB, in static memory.

- **`read [-f] PATH`**: `stream_open`, to read. Files, streams and databases (their TOML text) in the same way.
  - Reads until `ERROR_STREAM_END`, `ERROR_TIME_LIMIT` (nothing more now) or a full output. Look at how much still fits before each read, so that no message of a stream is taken and then lost; `output.c` gets `size_t output_room(void)`.
  - Nothing at all: `empty`, or `nothing waiting` for a stream. `ERROR_STREAM_LOST`: a line in `COLOR_DIM`, and it goes on. `ERROR_STREAM_MESSAGE_TOO_LONG`: its size, and stops.
  - A stream of messages: each on a line of its own. If the interface doesn't tell messages from bytes, a line end after each read that doesn't end in one, only for `RESOURCE_STREAM`.
  - **Not text**: a zero, a control character other than tab, line end and `\r`, or bytes that aren't UTF-8 (`kernel/utilities/utf8.h`; a character cut between two pieces is fine). Then `not text; read -f shows it anyway, hexdump its bytes`. A file is checked before anything is printed, as far as would be printed. A stream can't be read twice: it prints what it took, with `?` for the bad bytes, and says it at the end.
  - With `-f`: bad bytes as `?`. **In both, bytes 0x10 to 0x1f never reach the output as they are**: there they are colors (`COLOR_MARK`). `\r` before `\n` isn't shown; a tab goes to the next multiple of 8.
  - A file that doesn't fit shows its beginning, and the line that the output already adds says so.
- **`hexdump PATH [START]`**: `START` decimal, or hexadecimal with `0x`. Lines as those of `ram`: share its function, in `commands-system.c`, with an address of 64 bits.
  - Files and blocks: `block_open`, `block_read` from `START`, until the end or until the output is nearly full; then `goes on at 0x6800`.
  - Streams: `stream_open`, what is waiting; `START` is refused. Databases: their text, by `block_open`.
- **`write PATH TEXT...`**: more than one word says that a text with spaces needs quotes, as `set`.
  - A file: `stream_open` with `OPEN_WRITE | OPEN_CREATE | OPEN_END`, the text and `\n` in one write, `stream_flush`.
  - A stream: exactly the text, in one write. No room now: `no room now; run lets the programs read`.
  - A database that isn't a file: `use set or edit`. A folder: the text of its error.
  - To know which, look at the type first, as `ls` does (4.3a). `OPEN_END` on a stream does nothing.
  - Prints `12 bytes written`.

Tab: paths, for the first word that isn't `-f`.

## Tests

`test/pc/kshell-contents.c`, on `/tmp` and with streams in memory and a database of the test:
- `read`: empty, without a last line end, 1 MB, UTF-8 across two pieces, a zero in the middle, 0x10 to 0x1f with and without `-f`; a stream with nothing, with three messages, with one longer than 4 KB, with more than fits in the output: the rest is still there for the next `read`. A database.
- `hexdump`: 0, 1, 16 and 17 bytes, from the middle, after the end, a big file and its next start; `/dev/sd/data` if 7.11 is built.
- `write`: a new file, twice; a missing folder, a read-only place; a stream, a full one, a database.
- Each closes what it opened: no leaks, and the file can be opened as a database afterwards.
- `make test-all`.

## Documents

`doc/user/kshell.md`: "Files and other resources", with an example of each. Code map.
