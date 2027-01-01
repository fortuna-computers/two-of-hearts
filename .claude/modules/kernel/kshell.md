# Kshell

The small shell beside the kernel, in `kshell/`. How to use it: `doc/user/kshell.md`. How it works, and how to add a command: `doc/internals/kernel-kshell.md`. Its design and all its commands: `design.md` "Kshell". Why it is so: DECISIONS "Kshell: how it is built (4.2)" and the other entries on kshell of 2026-12-26.

## Code map

| File | What it has |
|---|---|
| `kshell/kshell.h`, `kshell.c` | `kshell_init`, `kshell_ask` (declared in `kernel/kernel.h`); the two threads, opening and closing, reading a line, showing the output; commands that go on with keys |
| `kshell/internal.h` | What the files below share. It includes `line.h`, `less.h`, `editor.h`, `view.h` and `cable-codes.h`, which the program `shell` can use alone |
| `kshell/key.h` | `KshellKey` |
| `kernel/utilities/utf8.h`, `utf8.c` | Characters to bytes and back |
| `kshell/cable-codes.c` | A terminal's bytes to keys, and the characters that it can show; also in the program `shell` |
| `kshell/cable.c` | The terminal: its keys, without the PC link's packets; its size; text and colors to codes; the answer to a script |
| `kernel/utilities/font.c`, `font.h` | Fortuna 7x14 as constants, and the shape of a character; also of the text mode of `graphics` |
| `kshell/display.c` | The grid of characters on a screen in the text mode: write, move, scroll, cursor; also after a crash |
| `kshell/keyboard.c` | The borrowed keyboards: movements of keys to `KshellKey`, with the layout of `kernel/input/`; locks, repeats, lights |
| `kshell/view.c` | Not the kernel's module `view`. The display and the cable as one; borrows the screen, opens the text mode, sets a mode if there is none (`kernel/screen/first-mode.h`) |
| `kshell/output.c` | The 128 KB of a command's output, `kshell_print`, and the colors of the log |
| `kshell/rows.c` | A text with colors, divided into the rows of the screen. The program `shell` has it too |
| `kshell/less.c` | The mode for long output |
| `kshell/editor.c` | The editor: a text in memory, its keys, its search and its screen; no files |
| `kshell/line.c` | The line being typed, and the history; also in the program `shell` |
| `kshell/command.c` | The tables of commands, words, Tab, `help` |
| `kshell/commands-basic.c` | `date`, `log`, `restart`, `exit` |
| `kshell/commands-parts.c` | `show`, `set`, `do` |
| `kshell/path.c` | The current folder, words to whole paths, the type of what is there, the prompt, and Tab for paths |
| `kshell/commands-folders.c` | `cd`, `ls` |
| `kshell/commands-contents.c` | `cat`, `hexdump`, `write` |
| `kshell/commands-edit.c` | `edit`: opens, saves and closes what the editor edits |
| `kshell/commands-change.c` | `set` with a path (`set_key`), `unset`, `rm`, `mkdir`, and Tab for keys |
| `kshell/commands-copy.c` | `cp`, `mv`: looks at both paths, asks, and shows the progress of `kernel/copy.h` |
| `kshell/commands-system.c` | `ps`, `tasks`, `heap`, `ram`, `wram` |
| `kshell/commands-programs.c` | `run`, `kill` |
| `kshell/commands-network.c` | `wifi`, `ping`: only through `/net`; what waits runs in `kshell_work` |
| `kshell/commands-bluetooth.c` | `pair`, and what shows when kshell opens without a keyboard (`kshell_wait_keyboard`); only through `/dev/bluetooth` |
| `kshell/crash.c` | After a kernel crash: finds a screen whose text mode starts, shows the reason (also before a key, `kshell_show_crash`), and starts the same loop alone |
| `kshell/check.c` | `check`: the parts, the free memory, the stacks, the waits for locks |
| `kernel/log.c` | `log_set_console` |
| `test/kshell/*.c` | Each part alone, also on the board; `less.c` has the output too, and `line.c` UTF-8 |
| `test/pc/kshell-editor.c` | What the editor draws, compared with a screen in memory |
| `test/kshell/editor.h` | Keys at random, for the two tests of the editor |
| `test/kshell/text-screen.h` | A screen of the test's own, only its crash calls, for the tests of the display and the editor |
| `test/kshell/output.h` | Runs a command and compares its output, with what is in red |
| `test/pc/kshell-copy.c` | `cp` and `mv`, by a script and by a person, between `/tmp`, the PC folder and slow or full cards in memory |
| `test/pc/kshell-parts.c` | `show`, `set`, `do` on the emulator's own drivers |
| `test/pc/kshell-folders.c` | `cd`, `ls` and Tab with paths, on `/tmp` |
| `test/pc/kshell-contents.c` | `cat`, `hexdump`, `write`, on `/tmp`, streams in memory, a database and a block |
| `test/pc/kshell-change.c` | `set` with a path, `unset`, `rm`, `mkdir`, on `/tmp` and a database of the test |
| `test/pc/kshell-edit.c` | `edit`, by a person at the link and in a terminal, on a card, `/tmp` and a database of the test |
| `test/pc/kshell-date.c` | `date`, with a clock chip of the test |
| `test/pc/kshell-system.c` | `ps`, and `ram` where the memory ends |
| `test/kshell/stack.c` | How much stack kshell needs |
| `test/nano/kshell.c` | On the board: opened by an interrupt, typed in by `scripts/pc_link/board_tests.py` |
| `test/pc/kshell-network.c` | `wifi` and `ping`, by a script and by a person, with the emulator's networks |
| `test/pc/kshell-programs.c` | `run` and `kill`, by a script |
| `test/pc/kshell-keys.c` | Commands that go on with keys: the question, the progress, a new screen meanwhile |
| `test/pc/kshell-pair.c` | `pair`, by a person and by a script, with the emulator's peers |
| `test/pc/script-user.h` | A script, or a person, at the computer's link, for the tests |
| `test/pc/kshell-crash.c` | After crashes of all kinds, and when something is stuck; each scenario with a computer of its own |
| `test/pc/computer.h` | The user of a computer, through a pipe or a terminal, for the tests |
| `test/pc/kshell.c` | The whole, through pipes and through a terminal |
| `test/pc/kshell-screen.c` | The same on the screen and in the terminal, with the keyboard; then opened without one |

## Decisions

- **2026-12-31, Ctrl-L.** (Andre asked for it and agreed to these picks of Claude's.)
  - It works only at the prompt, and the line being typed stays. Why: as in bash; the editor, the less mode and questions draw their own screen.
  - The cleared output is forgotten, so a screen that starts again doesn't show it. Why: it was cleared on purpose.
  - The terminal keeps what had scrolled out of it. Why: as in bash, nothing is lost by accident.
- **2026-12-31, More colors (4.4).** (Andre asked for more colors and left the choices to Claude, whose picks these are.)
  - Colors are named by what they mean (good, warning, folder), and commands use only those names. Why: the same thing looks the same in every command, and a color is changed in one place.
  - Yellow is new, for what works but deserves a look, such as a driver with errors; red stays for what failed or isn't normal. Why: if everything is red, nothing is.
  - The prompt is green, and red after a crash. Why: one always sees in which of the two kshells one is.
  - Color never says something alone. Why: a script gets no colors, and not everybody tells them apart.
  - `cat` and the editor don't color TOML and JSON. Why: it needs a reader of each format, a task of its own.
- **2026-12-31, More colors, as built (4.4).** (Claude's.) `kshell_print_log` gives `log_read` half of the output's free room. Why: the marks of the colors never cut the newest lines. The plan's assert that the output has twice the log's room doesn't hold in `test/small`, where both are 4 KB: there kshell shows the newest 2 KB of the log.
- **2026-12-30, The keyboard with the layout of `input`, as built (7.12.5).** (Claude's, not discussed.)
  - With Shift held, the number pad moves the cursor, also with Num Lock on. Why: the names of the keys come from `input`, so kshell does as the programs.
  - Scroll Lock does nothing, not even its light. Why: kshell has no use for it.
  - Ctrl with Alt, also the right one, gives nothing in any layout. Why: as before.
- **2026-12-30, The log's line about a screen without a framebuffer (14.2).** Once per screen, also when kshell only makes it black at the start: kshell borrows the same screen every time it opens.
- **2026-12-26, The terminal, as built (4.2.4).**
  - One character is always one column: those of two columns or of none (Chinese, emoji, joining accents) show as `?`. Why: the line, the rows of `less` and later the display's grid count characters.
  - The colors are reset after each piece of text. Why: the emulator may end at any moment, and the terminal must be clean then.
  - A terminal smaller than 20x4 is taken as one that didn't answer. Why: the prompt and the `less` mode need some room.
- **2026-12-26, The commands, as built (4.2.4).**
  - The text of a command's arguments also says how many it accepts. Why: one place to say it, so help and check can't disagree.
  - Tab leaves words with quotes alone. Why: no name that it completes has spaces yet. (Replaced by 4.3.1: Tab takes a word with quotes, and puts them.)
- **2026-12-26, The end of the kernel turns the log's console on (4.2.4).** `kernel_stop` and `kernel_restart` do it. Why: otherwise nothing would show while the computer stops with kshell open. The missed lines come after an empty line, since the cursor may be after the prompt.
- **2026-12-26, The screen and the keyboards, as built (4.2.5).**
  - When the screen restarts with kshell open, the title, the end of the last output and the line are shown again in both places. Why: the size may have changed, and it is one path for both.
  - `added_event` doesn't wake kshell's thread. Why: it looks every 10 ms anyway, since `console_read` can't wake it.
  - All keyboards count as one. Why: Shift on one then works for another, with nothing to keep per keyboard.
  - If the queue of key events fills, all held keys count as released. Why: a lost release would repeat a key for ever.
  - Num Lock is on, with its light, when kshell opens, and its key works (since 7.12.5; before, the pad always gave digits). Why: the light tells the truth, and it is as in the programs.
  - The font's data comes from the drawing, `fortuna.png` of the graphics card's repository, whose committed `fortuna.c` was older in `Z` and `[`.
- **2026-12-26, The commands on drivers and modules, as built (4.2.6).**
  - The words for a value's limits are in `kernel/value.c`. Why: the answers of actions, `check` and kshell then say the same.
  - For `set`, Tab gives `sound.` without a space, and only the parts with something to change. Why: `set sound` alone means nothing.
  - `set` with more than two words says that a text with spaces needs quotes, so its usage ends in `TEXT...`. Why: the plain usage wouldn't tell what was wrong.
  - An item of a list shows at most 16 fields, and `check` looks at the stacks of at most 64 threads; both say so when there are more. Why: kshell allocates no memory, so the room is fixed.
  - The `check` of the opening runs in the second thread, as any command. Why: if a lock is stuck, 4.2.8 can then offer the crashed way there too.
- **2026-12-26, The commands on the system, as built (4.2.7).**
  - `ps` shows the 64 newest programs and `tasks` 64 threads; both say how many more there are. Why: as for `check`, the room is fixed.
  - Kshell sorts by itself. Why: `qsort` may allocate memory.
- **2026-12-26, After a crash and when stuck, as built (4.2.8).**
  - `part_after_crash` is the only sign that says so, for kshell, the log and the list of programs. Why: one flag can't disagree with itself.
  - What was typed before the question about something stuck is dropped. Why: it would be taken as the answer, and `c` crashes the kernel.
  - The cable is opened before the rest, in the thread that reads it. Why: the question about a stuck opening needs it.
  - Ctrl-D is as the command `exit`. Why: after a crash both must be refused in the same way.
- **2026-12-27, `pc-link` notices Ctrl-\ on the Nano too (3.5.2).** Closed kshell no longer reads the cable. Replaces `KSHELL_OPENS_FROM_CABLE` of 4.2.9.
- **2026-12-27, Commands from a script (3.6.2).** (Andre.) A line that begins with the byte 0x01 comes from a script: kshell answers it whole, without colors or pages, between marks. Why: a script knows where an answer ends, and a change in kshell's look breaks nothing. It stays text, so any serial terminal still works, and it works after a crash. Rejected: a tool that acts as a person, presses Page Down, removes the codes and waits for the prompt. Smaller choices (Claude's picks, Andre agreed):
  - The tool's command is `kshell COMMAND...`; without commands it is the interactive one (3.7.1.2). In Python, `computer.kshell(command)`.
  - The tool closes kshell only if it opened it, and never after a crash.
  - A script's commands don't show on the computer's screen and aren't in the history.
  - The tool's status says whether the commands ran, not whether kshell answered with an error. Why: kshell's commands have no result of their own.
  - The answer repeats the command. Why: the tool asks "are you there?" several times while kshell opens, and a late answer mustn't be taken for the next one.
- **2026-12-27, Kshell drops the packets that reach it (3.6.2).** (Claude's pick, Andre agreed.) It uses the packet reader itself, on what `console_read` gives. Why: a PC program that connects while kshell is open left odd keys in the line, in the worst case an Enter or `c`, which crashes the kernel when something is stuck. Rejected: `pc-link` passing on what it reads, since kshell must work when `pc-link` is broken. On a crashed Nano a packet still opens kshell, which does no harm.
- **2026-12-27, Commands from a script, as built (3.6.2.1).**
  - In the less mode the script's line is read to its end and dropped. Why: its Enter would run what a person had half typed.
  - The question about something stuck first empties the line. Why: with a script's command, a person's line may be there.
  - After an answer kshell forgets that output. Why: a screen that starts again would show it.
- **2026-12-27, The PC tool's kshell commands, as built (3.6.2.2).**
  - Whether the script opened kshell is known from its title, which comes only when it opens. Why: the plan took "no answer in 0.5 s" for that, and would have closed the kshell of a person on a slow computer or in the less mode.
  - After a command without an answer, the next one first looks whether kshell answers. Why: kshell may be asking about something stuck, where a `c` in the command crashes the kernel.
- **2026-12-28, The commands on resources (4.3).** (Claude's picks, Andre agreed.) Beside what `design.md` "Kshell" has:
  - The prompt shows the current folder, and is plain `kshell>` in `/`. The folder stays the same after `exit`.
  - `ls` always shows type, size, date and name. No short form, and no wildcards. Tab completes paths, and puts the quotes when a name has spaces.
  - `write` adds a line end on a file, and sends exactly the text on a stream. Why: a file gets lines, a stream gets messages.
  - `set`: a first word with a `/` is a path, anything else a driver or module; a database in the current folder is `./notes.toml`. Why: both forms keep the same word without guessing.
  - `set` keeps the type of a key that exists. A new one is a number, a yes/no or a text, by how it looks. Why: a text such as `40` mustn't become a number by accident.
  - `cp` and `mv` to a folder that exists put the thing in it, as in Unix. The kernel's `files_copy` wants the full new path; kshell adds the name.
  - Long copies show a line with their progress, and Ctrl-C cancels.
  - From a script nobody can answer: `cp` and `mv` don't replace without `-f`; `edit`, and `run` without a time, are refused.
  - `ps 12` in detail has its own entry, "`ps 12` in detail (4.3.9)".
  - Chosen while writing the plans, not seen by Andre: a command that needs keys has a second part, in kshell's own thread (`kshell_then`). Why: only that thread reads keys, and only the other one may get stuck.
- **2026-12-28, The editor (4.3).** (Andre chose the keys; the rest are Claude's picks, Andre agreed.)
  - It is used as `nano`: one just types, Ctrl-S saves, Ctrl-Q leaves, Ctrl-F searches, and the last row shows the keys. Why: nothing to remember when something is wrong, and less code. Rejected: a small `vi`, with modes.
  - Ctrl-K cuts lines and Ctrl-U pastes them. No undo at first; Ctrl-Q asks before losing changes.
  - Long lines don't wrap: the view moves sideways.
  - Text up to 1 MB, as databases. A file that doesn't exist is created at the first save.
  - An ordinary file is written over the old one. Why: programs that have it open see the new text. The cost: a power cut at that instant can damage it. Rejected: a new file that then takes the name, which leaves them with the old one.
- **2026-12-28, The current folder, `ls` and Tab with paths, as built (4.3.1).**
  - A word typed with a quote keeps its quotes when Tab completes it, also if the result needs none. Why: whoever typed one may go on with a name with spaces.
  - Tab doesn't offer names with control characters. Why: a line can't hold a line end.
  - `ls` of a link to a folder lists that folder; of any other link it shows the link. Why: one that leads nowhere must still be visible.
  - A date of exactly 1970 shows as none. Why: `/` and `/dev` say so for what has no date.
  - The prompt has at most 60 characters of the folder. Why: a fixed room, also after a crash.
  - A `\` at the end of a word goes after the last quote. Why: inside, it would keep the quote open.
- **2026-12-30, Every open of kshell waits at most 10 s (7.15.1).** Those of databases too. Why: with no limit, one that is never ready would leave the command waiting for ever.
- **2026-12-30, `cd` and `ls` take the memory of their path while they run (7.15.1).** Why: it was 1 KB of static variables, and the memory budget had only 50 bytes left.
- **2026-12-28, `read`, `hexdump` and `write`, as built (4.3.3).**
  - Their buffers come from `mem_alloc`, not from static memory. Why: the test build has under 4 KB of the Nano's internal memory left, and opening anything allocates anyway.
  - A read of a stream that fills its buffer counts as part of a longer run of bytes, and gets no line end. Why: the interface doesn't tell bytes from messages, and text in bytes would be broken every 4 KB. The cost: a message of exactly 4,096 bytes joins the next one.
  - A stream is read only as far as the worst case still fits in the output (all tabs). Why: what was taken and not shown would be lost.
  - DEL and U+0080 to U+009F aren't text. Why: the resolver's action `read` says the same.
- **2026-12-28, `run`, `kill` and commands that go on with keys, as built (4.3.2).**
  - When the progress moves again, the question about something stuck goes away by itself. Why: then it isn't stuck.
  - A script's command that arrives while kshell waits for a key, or asks about something stuck, is dropped whole. Why: a `c` in it crashed the kernel when something was stuck.
  - What was typed before a question, or before the line of `run`, is dropped before the line shows. Why: all that is typed after seeing the line then counts.
  - While a script's command runs, a new screen waits, and is shown again after the answer. Why: the screen shows a person's line, not the script's.
  - `kill` waits until the program is off the list, not only stopped. Why: `ps` right after it must not show it.
  - `scripts/pc-link.py` has no option for a `run` over 30 s. Why: several `run` do, or `seconds=` in Python.
- **2026-12-28, `set` with a path, `unset`, `rm` and `mkdir`, as built (4.3.4).**
  - The value that `set` prints has quotes if it is a text. Why: a text `40` and a number `40` would look the same.
  - A new key with a whole number over 64 bits becomes a decimal. Why: the plan's order of types; what is printed shows it.
  - `rm` and `mkdir` work only directly in a folder. Why: a file opens as a database too, so `rm a.toml/title` would remove a key.
  - `rm` looks at the last name as it was typed, and refuses `x/..` and `""`. Why: as paths they mean a folder that nobody named.
  - `set` doesn't create a file that isn't there. `unset`, `rm` and `mkdir` print nothing when they work, as `cd`.
  - Which format a mistake is said to be in comes from the file's own name, also through a link. Why: the resolver chooses it so.
- **2026-12-28, The editor, without files, as built (4.3.6).**
  - Ctrl-S in a text that is read only says `read only`, and the caller hears nothing. Why: there is nothing to save.
  - Ctrl-U leaves the cursor at the start of its line, after what was pasted. Why: pasting several times keeps the order.
  - A last line that was cut without a line end gets one when it is pasted before another line. Why: what is cut and pasted are whole lines.
  - The column in the last row counts tabs as they show, not characters.
  - A line far from what shows comes to the middle of the screen; one just outside, alone at the edge. Why: after a search one sees what is around it.
  - After Ctrl-Q's question, keys other than `y`, `n` and Esc do nothing. Why: a wrong key must neither lose the text nor hide the question.
  - What it draws is tested on the PC only, on a screen in memory. Why: over the cable the drawings of 10,000 keys are megabytes.
- **2026-12-29, The command `edit`, as built (4.3.7).**
  - A save sets the file's size before it writes. Why: if the longer text doesn't fit, nothing has changed yet. (The plan had the write first.)
  - The emulator's terminal gives Ctrl-S and Ctrl-Q as keys. Why: Ctrl-S stopped the terminal instead of saving.
  - It refuses blocks, as `read` does. A script's line that comes during the editing is dropped, and the editor stays. Why: a script must not lose a person's text.
  - The text stays in one piece of memory. Why: on the Nano a key at the start of 1 MB takes 14 ms in a row of keys and 39 ms alone, under the limit of 50 ms.
- **2026-12-29, `cp` and `mv`, as built (4.3.5).**
  - What can't be replaced anyway (a folder with something in it, a file by a folder, something by itself) is an error without a question. Why: nobody should answer for nothing.
  - The command looks first whether both folders take changes. Why: the kernel's `ERROR_FILE_READ_ONLY` may be about either path, and the wrong one would show.
  - `mv` to the same name in other capitals doesn't ask. Why: nothing is replaced.
  - Sizes under 10 MB show in KB. Why: with many small files the line then still changes, and the question about something stuck doesn't come.
  - `mv` says only `moved`, without a size. Why: within one device nothing is counted.
  - The progress of any command first shows after 200 ms. Why: a quick one doesn't blink.
- **2026-12-29, `date`, as built (4.3.8).**
  - The date and time are typed in one form only, all digits. Why: the kernel's `folder_date_from_text` takes a minute of `-1`.
  - If the clock can't be set, the error begins with `/dev/clock:`. Why: it tells a problem of the clock from a date typed wrong.
- **2026-12-29, Buffers that are never used at the same time are one (7.9.2).** (Claude's pick.) The words of a command and those of Tab, which only works at the prompt; and in `commands-parts.c` an item of a list and the texts. Why: the memory budget of `make test-small` was used up.
- **2026-12-30, `ps 12` in detail (4.3.9).** What it shows is DECISIONS "Kshell shows what a process is doing, not only its numbers".
  - Only kshell gets the new details (since when a thread waits, who has a lock, what is open, the position in the code), by functions of `process.h`. (Andre.) Why: after a crash `/proc` can't be opened, so the functions are needed anyway, and nothing else needs the details yet. `/proc` can get them later from the same functions. Rejected: in `/proc` too, an interface to keep.
  - Kshell shows the position in the program's file, `at 0x178`, on both platforms, and the PC tool puts the function and line in its place. (Andre.) Why: the same everywhere, also after a crash, when the emulator can't safely start `addr2line`. The cost: on the screen there is only the number. Rejected: the emulator's kshell finding the names itself.
  - The rest are Claude's picks, Andre agreed. The time of a wait is that of the present call, with the time in kshell. Of several streams the first shows, and how many more. In a call the position is that of the library's function that made it. Why: who called that is the chain of calls, which was rejected.
  - `paused` shows only for `/proc/12/pause`. Why: kshell itself pauses all.
  - After a crash it takes no locks, and says where a list is damaged.
  - `check` gets the thread that waits too long for a lock, from 10 s on, as a task of its own (4.3.10).
  - Chosen while writing the plans, not seen by Andre: the functions give one item for each call. Why: kshell's memory is static, and small on a microcontroller. The tool names the positions only in `kshell "ps 12"`, not in the interactive kshell, whose text comes in pieces.
- **2026-12-30, `ps 12`, as built (4.3.9.3).** A stack that isn't known shows as `-`, and a path that isn't known as `(no path)`. Control characters become `?` also in the names of the program and its threads. Why: the program chooses them. The layout is in [doc/user/kshell.md](../../../doc/user/kshell.md#programs-and-threads).
- **2026-12-30, The names in `ps 12`, as built (4.3.9.4).** A position also stays when `addr2line` knows the function but not the line. Why: a name with `??:0` says less than the number looks up. How it looks is in [doc/user/pc-link.md](../../../doc/user/pc-link.md#kshell).
- **2026-12-30, `check` and the waits for locks, as built (4.3.10).** The words of the wait come from one function for `ps 12` and `check` (`kshell_print_wait`). The limit is a variable, so that a test can lower it. What it prints is in [doc/user/kshell.md](../../../doc/user/kshell.md#what-looks-wrong).
- **2026-12-30, `wifi` and `ping`, as built (7.15.9).** (Claude's, not discussed.)
  - The question for the password is erased at Enter. Why: its length doesn't stay on the screen.
  - The lines of progress count the seconds only up to the limit of the wait. Why: a line that always changes would hide something stuck.
  - Each ping has a stream of its own. Why: an answer that comes late isn't taken for that of the next ping.
  - A network whose first join failed, left by a program, is treated as new. Why: it isn't joined by itself, so it isn't "known" to a person.
  - An empty password for a known network changes nothing. Why: it would try to join it as an open one.
  - `wifi forget` works with the radio off. Why: it needs no radio.
