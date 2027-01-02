# neatvi

The editor `vi`, in `/rom/bin`. By Ali Gholami Rudi. `programs/tools.mk` says how it is built, and `doc/internals/rom.md`, "The
tools", why so. Its own manual is the file `README`.

- Version: commit `cdc761222833a24e383b0fe213d313e8b83e29c7` of https://github.com/aligrudi/neatvi.
- License: ISC, at the top of `vi.c`.

Left out: `lsp.c` and `json.c`, the client of servers for programming languages, whose functions are in
`programs/tools/vi-without-lsp.c`; `stag.c`, another program; `neatvi.sh`, `test.sh`, `test/` and the Makefile.

Each change of ours is marked: `grep -rn "Two of Hearts:" third_party/neatvi --include=*.[ch]` lists them.

- `cmd.c`: `vfork` in place of `fork`. Ctrl-C ends the command, by the terminal and not by a group of programs. The end of
  a command is noticed without `POLLERR`, and a long text is written without waiting, or a filter that writes while it reads
  would lock up, on Linux too. `cmd_unix`, which needs local sockets, is taken out.
- `term.c`: Ctrl-Z does nothing, and the screen from before comes back at the end. Without its terminal `vi` ends.
- `vi.c`: the arrows, Home, End, Page Up and Page Down.
- `lbuf.c`: the first change after opening a file counts as one. Without this `:q` loses it, on Linux too.

To update it, copy the same files again from a newer commit, make the marked changes again, and run `make test`, whose
`user/tools` and `user/vi` test it.
