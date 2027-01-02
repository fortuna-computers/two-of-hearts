#!/bin/bash
# make-rom.sh FOLDER LIBRARY: makes there the files of the tests' image of /rom, always the same: what
# test/kernel/file-tests.h expects in tree_content, and what test/kernel/rom.c adds. LIBRARY is the compiled
# user-test.1, for test/kernel/process-libraries.c.
set -e
export LC_ALL=C TZ=UTC
[ -n "$1" ] && [ -f "$2" ] || { echo 'make-rom.sh: which folder, and which library?' >&2; exit 2; }
library=$(realpath "$2")
rm -rf "$1"
mkdir -p "$1"
system_settings=$(realpath "$(dirname "$0")/../rom/settings/system")
links=$(realpath "$(dirname "$0")/../rom/bin")
sound_files=$(realpath "$(dirname "$0")/sound-files")
cd "$1"

# Every file has the first bytes of this one, which are tree_byte of file-tests.h.
python3 -c '
import sys
sys.stdout.buffer.write(bytes((i * 7 + i // 512 + i // 65536) & 255 for i in range(300000)))
' >300000.bin
put() { head -c "$2" 300000.bin >"$1"; }

mkdir -p folder/nothing folder/deeper many sorting/a
mkdir programs # the Makefile puts the board's test programs there
name_of_255=$(printf '0123456789%.0s' {1..25})abcde
put empty.txt 0
put one 1
put sector.bin 512
put 'sector and one.bin' 513
put large.bin 100000
put program 700
chmod u+x program
put kept.txt 20
put 'Ação é ñ.txt' 30
put '😀.txt' 31
put "$name_of_255" 32
put folder/inside.txt 600
put folder/deeper/deepest.txt 40
ln -s folder/inside.txt link
ln -s ../folder 'folder/link up'
ln -s '/ação/none' 'link to nothing'
for n in {0..999}; do printf '%d' "$n" >"many/file$n.txt"; done

for size in 4095 4096 4097; do put $size.bin $size; done
printf 'capital' >A.txt
printf 'small' >a.txt
# Where sorting by whole paths, or without regard to capitals, gives another order.
for name in a/b a-b ab 'a b' 'a!' B b é z; do printf '%s' "$name" >"sorting/$name"; done
printf '[sound]\n# In percent\nvolume = 70\n' >settings.toml
mkdir settings # for test/kernel/settings.c
printf '# How loud\nvolume = 70\nlist = [1, 2]\n\n[window]\n# In pixels\nwidth = 640\nheight = 480\n' >settings/test
cp "$system_settings" settings/system # the real one, for test/kernel/system-time-zone.c
mkdir sounds # for the tests of soundfiles.1
cp "$sound_files"/* sounds
rm sounds/README.md
cp -a "$links" bin # only links: the build adds the programs
mkdir lib
cp "$library" lib/both.1
head -c 600 "$library" >lib/torn.1 # damaged
printf 'x' >.hidden
printf 'x' >folder/.hidden

# The dates last, and those of folders after what they have.
find . -depth -exec touch -h -d '2026-01-02 03:04:05' {} +
touch -h -d '1969-12-31 23:59:59.5' one
touch -h -d '2024-02-29 13:45:58.123456789' folder/inside.txt
touch -h -d '2040-05-06 07:08:09' link
touch -d '2025-01-01 00:00:00' folder
