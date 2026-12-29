# Kshell: the command `edit` (4.3g)

Goal: `edit PATH` for files and databases. After 4.3a, 4.3b, 4.3f and 7.5c4.

Decisions: `modules/kernel/kshell.md` "The editor (4.3)"; `modules/kernel/resolver.md` "A saved text is compared with the text that was opened"; DECISIONS "Invalid text saved over an open database is refused".

## How (`kshell/commands-edit.c`)

1. The command, in `kshell-work`: refused from a script (`edit needs a person`). `block_open` with `OPEN_WRITE`, and the `Block` stays open until the end: a database gives its text, and a save then changes only what was edited (7.5c3, 7.5c4).
   - `ERROR_FILE_READ_ONLY`, or a module without `update`: opens again only to read, and the editor is `read_only`.
   - `ERROR_FILE_NOT_FOUND`: an empty text and no `Block`, if the folder it is in exists; the last row says `new file`.
   - A stream or folder: `edit is for files and databases`. Over 1 MB, or not text by the rule of `read` (4.3c, share the function): said, and closed.
   - `kshell_then(edit)`.
2. `edit`, in kshell's thread: shows the editor and gives it the keys. `KEY_NEW_SCREEN`: `editor_resize` and all again. `KEY_SCRIPT`: the line is read and dropped, with no answer, as in the less mode, but the editor stays: a script must not lose a person's text. The PC tool then says that kshell doesn't answer; look at what it says today for the less mode, and have the message name the editor too.
3. **`EDITOR_SAVE`**: `kshell_work(save, "saving", NULL)`:
   - without a `Block`: `block_open` with `OPEN_WRITE | OPEN_NEW`;
   - `block_write` at 0, `block_resize` to the size, `block_flush` with `bad_line`. If the text got longer the write already did it; a resize to the same size does no harm.
   - Worked: `saved, 1,204 bytes`, `changed` is false. `ERROR_BAD_TEXT`: `not saved: line 12 isn't valid TOML`, and the cursor goes there. Another error: its text. In all of them the editor goes on, with the text.
   - A file named `.toml` or `.json` that nobody has open as a database is ordinary text for the resolver, so it is saved whatever it has. The editor then reads it with `toml_read` or `json_read`, and says `saved, but line 12 isn't valid TOML`, with the cursor there (OPEN_QUESTIONS "A mistake in a file that nobody has open").
4. **`EDITOR_LEAVE`**: `kshell_work` closes the `Block`. After a save that failed, `block_abandon`, so that the close doesn't try again; the same if nothing was saved. Then the screen is as after the less mode.

If kshell asks about something stuck during a save and the user crashes the kernel, the text is lost: `doc/` says so.

## Tests

- `test/pc/kshell-edit.c`, by a user in a terminal (`computer.h`), on `/tmp` and a card: open, type, save, leave; the file byte by byte. Longer and shorter than before; a new file, saved and not saved; in a missing folder; read only; `/rom`; a folder; a stream; not text; 1 MB and a byte more.
- A module's database with a value that changes by itself: only the edited key reaches `update`. A mistake: the line, corrected, saved. A key that the module refuses.
- A file open as a database by a program of the test, edited: it sees the new value after the save.
- `.toml` with a mistake: saved, and said. A full `/tmp`: the error, and the text still there.
- The screen changes size, and a script sends a command, in the middle of the editing.
- `test/pc/kshell-screen.c`: a screenshot of the editor in the comparison, if the others there have one.
- `make test-all`. On the Nano, over the cable: a file of 1 KB and one of 1 MB on the card. Write the time of a key at the start of the 1 MB in `kshell.md`; over 50 ms, tell Andre before changing the design. Send Andre a screenshot.

## Documents

`doc/user/kshell.md`: "The editor", with its keys and what a power cut during a save can do; the list. `doc/user/pc-link.md` if the tool's message changed. Code map.
