# libvterm

It understands the codes of a terminal (VT220 and xterm), keeps the screen that they make, and turns keys into what xterm
would send. By Paul Evans; this is Neovim's fork. Only `library/terminal/` uses it.

- Version: commit `934bc2fbf21800ac3458a499df8820ca5fb45fd3` of https://github.com/neovim/libvterm, taken from the
  [Fortuna Graphics Card](https://github.com/fortuna-computers/fortuna-graphics-card), which has used it with tmux and
  Neovim.
- License: `LICENSE`, MIT.

`include/` and `src/` are the author's, with one change: `VTERM_MAX_CHARS_PER_CELL`, in `include/vterm.h`, is 1 in place
of 6. A cell then keeps only its first character, so an accent that comes as a character of its own is lost, and the
memory is less than half: on the card, 110 KB in place of 236 for 91x34. Don't edit anything else. `src/encoding/*.inc`
come from the `.tbl` beside them, by libvterm's own `Makefile`, which isn't here.

What it does badly, and `library/terminal/` works around:

- It doesn't check whether there was memory.
- With a single column, a wide character makes it write outside of the screen.
- After the screen gets smaller, the cursor that a program had saved and the region that scrolls may be outside of it,
  and it writes there.
- It loses a character of UTF-8 that is cut between two calls, if the first one began with ASCII.
- U+0080 to U+009F, which have no width, take the cursor to the left of the screen, where it then writes.
- Over 1,023 characters at once with wrong UTF-8 at the end are written beyond its buffer.
- Wrong UTF-8 may give a character beyond the last of Unicode.
- When the size changes while the other screen shows, the lines that it gives for the history are of that one, not of the
  main one.
- It doesn't say that a reset ends the asking for the mouse.
- With Alt, it sends only one byte of a character that isn't ASCII.

To update it, copy the two folders again from a newer commit, make the change, and run the tests `test/pc/terminal`,
`terminal-core`, and the board's `terminal-speed`.
