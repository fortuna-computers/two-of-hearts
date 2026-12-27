# Kshell answers a script (3.6b1)

Goal: a program on the other end of the cable gives kshell a command and gets its whole answer as plain text, also after a crash; and packets that arrive while kshell is open are no longer keys. Kshell only: the PC's side is 3.6b2. All of it is tried in the emulator.

Decisions: `modules/kernel/kshell.md` "Commands from a script (3.6b)" and "Kshell drops the packets that reach it (3.6b)".

## The script line

What a script sends, and what comes back:

```
\x01 show fs \r
\r\n \x02 show fs \n   the answer's lines, each ending in \n   \x03 \n
```

(No spaces around the bytes `\x01`, `\x02`, `\x03`; the command itself is sent as it is.)

- The answer goes out only when the command has ended, in one go, so nothing else of kshell's is between `\x02` and `\x03`. A command's output never has these bytes: `output.c` (`keep`) turns control characters into `?`.
- No colors, no pages, no `\r` in it. An empty command (`\x01\r`) gives `\x02\n\x03\n`: that is how a script asks "are you there?".
- It goes only to the cable. The display shows nothing of it, and it isn't in the history. What was being typed by a person is shown again, with the prompt, on the cable (`line_show`).
- At most 255 bytes. What doesn't fit is dropped, and the command that comes back shows it.

## Steps

1. **Packets out of the keys**, in `kshell/cable.c`. All bytes of `console_read` go through a static `PacketReader` (`kernel/pc-link/packet.h`; `saves_text` false, the packets ignored), and its text into a queue of 512 bytes, from which `read_byte_as_key` takes. Read at most 64 bytes, only when the queue is empty; when nothing arrives, call `packet_reader_quiet`. Text that doesn't fit in the queue is dropped (it can only come after a stray zero).
   - `cable_open` starts the reader and hands it one zero byte. Why: `pc-link` may have read the first half of a packet before the pause (`read_link` in `pc-link.c` stops at once), and the rest would be keys. After that zero the rest counts as a broken packet, and real text comes out after 100 ms of silence. So the terminal's answer about its size comes 100 ms later: raise `ANSWER_US` from 200 to 300 ms.
   - It takes no lock and allocates nothing, so it works after a crash. It costs about 4.8 KB of static memory, which is internal memory on the Nano.
2. **The key**: `KEY_SCRIPT` in `key.h`, given by `parse_text` for the byte 0x01. Only the cable gives it: Ctrl-A on a keyboard stays `KEY_CTRL('A')`, which does nothing.
3. **Reading the line**, in `kshell.c`: when `read_line` gets `KEY_SCRIPT` it reads keys from the cable alone, without showing them, into a `KshellLine` of its own, up to `KEY_ENTER`. It is given up after 1 s without a key, for a person who pressed Ctrl-A in a terminal. Other keys that `line_key` doesn't take do nothing.
4. **Running it**: the same way as `run_command`, with the question after 5 s if it is stuck, but with an answer to the cable in place of `show_output`. `cable.c` gets a function that writes an output without its color marks.
5. **In the less mode** `KEY_SCRIPT` leaves it, as `q` does. The rest of that line is lost, and the script asks again (3.6b2 repeats its empty line until it is answered). Do nothing about it in the question of something stuck: there only `w` and `c` count, and a script sends no command before its empty line was answered.
6. Documents, below; the open question "What should kshell do with packets that arrive while it is open?" leaves `OPEN_QUESTIONS.md`; the Code map of `modules/kernel/kshell.md`, if a file is added.

## Tests

- `test/kshell/cable.c`: keys around a whole packet; a packet cut in two reads; the second half of a packet right after `cable_open`; a hello; text after a zero comes out after 100 ms; the size answer still works; 0x01 gives `KEY_SCRIPT`. It replaces `console_read` or uses what the test has now.
- `test/pc/kshell.c` (or a new file beside it, if it gets long), with a user on the link:
  - `\x01\r` and `\x01show\r`: exact bytes of the answer, no escape codes, no colors.
  - `help` and `log` with more than a page, whole; an output over 128 KB (with its last line that says so), if a present test already makes one.
  - A line half typed by a person is still there afterwards, and Up doesn't give the script's command.
  - From the less mode: one `\x01\r` leaves it and a second one is answered.
  - An unknown command, a missing quote, 300 bytes.
  - `\x01exit\r`: answered, and then kshell closes.
  - 0x01 and then nothing: after 1 s kshell takes keys again.
- `test/pc/kshell-crash.c`: `\x01show\r` after a crash, and after a crash with the parts' lock taken. A command that takes 7 s (`do things slow`): the question comes, and then the answer, whole.
- With the display (`test/pc/kshell-screen.c`): the picture is the same before and after a script line.
- `test/kshell/stack.c` still passes: under 8 KB after a crash.
- `test/pc/pc-link-tool.sh` or `pc-link.py`: with kshell open, `show` ends with "is kshell open there?" as today, and the line that a person had half typed hasn't changed.
- `make test`, `make test-memory`, `make test-threads`. On the board: `make nano-test TESTS="kshell crash console"`.

## Documents

- `doc/internals/kernel-kshell.md`: a section "Commands from a script", with the bytes; `cable.c` in "Parts".
- `doc/user/kshell.md`: Ctrl-A in a terminal, in "Oddities".
- `doc/user/pc-link.md` ("show, set and do"): the odd characters no longer appear. `doc/internals/pc-link.md` ("The module"): packets while kshell is open are dropped.

## Left open

Nothing.
