# sbase

The small tools of a Unix, such as `ls` and `grep`, in `/rom/bin`. By the suckless project. `programs/tools.mk` says which
are built, and `doc/internals/rom.md`, "The tools", how.

- Version: commit `405b24f8e940e6d6ebb9b33a17c6205c7d5131dc` of https://git.suckless.org/sbase.
- License: `LICENSE`, MIT.

Here are the `.c` and `.h` of its folder, `libutil/`, `libutf/`, `bc.y` and `bc.library`, and two files that are made, so
that the build doesn't need to:

- `bc.c`, by `bison -l -o bc.c bc.y`, with GNU Bison 3.8.2. Make it again after each change in `bc.y`.
- `getconf.h`, by sbase's `scripts/getconf.sh > getconf.h`.

Left out:

- `make/`, `tests/`, `scripts/`, the pages of the manual and the Makefiles.
- What could only fail or do nothing on our system: `chroot`, `mknod`, `chown`, `chgrp`, `link`, `cron`.
- What nobody uses: `sha224sum`, `sha384sum`, `sha512-224sum`, `sha512-256sum`. What they share with the others is still in
  `libutil/`.

Each change of ours is marked: `grep -rn "Two of Hearts:" third_party/sbase` lists them.

To update it, copy the same files again from a newer commit, make those two, make the marked changes again, and run `make test`, whose
`user/tools` and `user/tools-files` compare the tools with the same files on Linux.
