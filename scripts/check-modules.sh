#!/bin/bash
# check-modules.sh PROGRAM.elf: fails if the linker left out a module that announces itself with
# MODULE (kernel/module.h). Nothing names those files, so it could, and nobody would notice.
cd "$(dirname "$0")/.." || exit 1
symbols=$(riscv32-esp-elf-nm "$1") || exit 1
expected=$(grep -rhoE '^MODULE\([a-z0-9_]+\);' --include='*.c' --exclude-dir=managed_components \
             kernel kshell platform/nano | sed -E 's/MODULE\((.*)\);/\1/' | sort)
found=$(sed -nE 's/^[0-9a-f]+ r ([a-z0-9_]+)_module$/\1/p' <<<"$symbols" | sort)
missing=$(comm -23 <(echo "$expected") <(echo "$found"))
[ -z "$missing" ] && exit 0
echo "$1: the linker left out these modules:" $missing >&2
exit 1
