#!/bin/bash
# The image of /rom: the script that makes it, and the emulator with good and bad ones.
# BUILD is the folder with the compiled emulator.
emulator=$BUILD/emulator
make_rom=scripts/make-rom.py
tmp=$(mktemp -d)
failed=0
trap 'kill -9 $(jobs -p) 2>/dev/null; rm -rf "$tmp"' EXIT

fail() {
    echo "failed: $1"
    failed=1
}

# ---- The script ----

# refuse TEXT ARGUMENT...: make-rom.py must fail, say why, and leave no image.
refuse() {
    local text=$1 output
    shift
    output=$("$make_rom" "$@" 2>&1) && fail "make-rom.py $*: didn't fail"
    [[ $output == *"$text"* ]] || fail "make-rom.py $*: no \"$text\" in: $output"
    [ -z "$(ls "$tmp"/refused.img* 2>/dev/null)" ] || fail "make-rom.py $*: left an image"
}

# pack FOLDER IMAGE [OPTION...]
pack() { "$make_rom" --version "${version:-1.0}" "${@:3}" "$1" "$2" || fail "can't pack $1"; }

good=$tmp/good.img
tree=$tmp/tree
mkdir -p "$tree/folder"
echo 'the content of a file' >"$tree/folder/file"
ln -s folder/file "$tree/link"
pack "$tree" "$good"
"$make_rom" --list "$good" >"$tmp/list" || fail "--list refused a good image"
grep -q '^version 1.0, [0-9]* bytes, 3 files$' "$tmp/list" || fail "--list: $(cat "$tmp/list")"
grep -q '^file  *22 .* folder/file$' "$tmp/list" || fail "--list: $(cat "$tmp/list")"
grep -q '^link .* link -> folder/file$' "$tmp/list" || fail "--list: $(cat "$tmp/list")"

touch -d '2020-01-01' "$good"
date_before=$(stat -c %Y "$good")
pack "$tree" "$good"
[ "$(stat -c %Y "$good")" = "$date_before" ] || fail "an unchanged image was written again"
version=2.0 pack "$tree" "$tmp/other-version.img"
size=$(stat -c %s "$good")
pack "$tree" "$tmp/exact.img" --max-size "$size"
cmp "$good" "$tmp/exact.img" || fail "--max-size changed the image"
refuse "would have $size bytes, and at most $((size - 1)) fit" \
    --version 1.0 --max-size $((size - 1)) "$tree" "$tmp/refused.img"
version=$(printf 'v%.0s' {1..60}) pack "$tree" "$tmp/long.img"
"$make_rom" --list "$tmp/long.img" | grep -q "^version v\{35\}, " || fail "a long version isn't cut"

# with NAME COMMAND...: a folder $tmp/NAME made by the command, which runs in it.
with() {
    mkdir "$tmp/$1"
    (cd "$tmp/$1" && "${@:2}")
}
with fifo mkfifo a-fifo
refuse "a-fifo: not a file, a folder or a link" --version 1 "$tmp/fifo" "$tmp/refused.img"
with name touch $'bad\xff'
refuse 'bad\xff: its name isn'"'t UTF-8" --version 1 "$tmp/name" "$tmp/refused.img"
with target ln -s "$(printf '%01024d' 0)" a-link
refuse "a-link: the link's target has more than 1023 bytes" --version 1 "$tmp/target" \
    "$tmp/refused.img"
with target-fits ln -s "$(printf '%01023d' 0)" a-link
pack "$tmp/target-fits" "$tmp/target-fits.img"
refuse "good.img: not a folder" --version 1 "$good" "$tmp/refused.img"
refuse "No such file" --version 1 "$tmp/none" "$tmp/refused.img"
refuse "needs --version" "$tree" "$tmp/refused.img"
refuse "needs --version" --version 1 --version-from "$tmp/version.h" "$tree" "$tmp/refused.img"

# --add: in a folder that is there, in others that aren't, and the order is still that of the names.
echo 'added' >"$tmp/added"
touch -d '2026-01-02 03:04:05 UTC' "$tmp/added"
pack "$tree" "$tmp/added.img" --add "folder/a=$tmp/added" --add "new/inside/b=$tmp/added" --add "new/c=$tmp/added"
added=$("$make_rom" --list "$tmp/added.img") || fail "--list refused an image with added files"
[ "$(awk 'NR > 1 { print $5 }' <<<"$added" | tr '\n' ' ')" = 'folder folder/a folder/file link new new/c new/inside new/inside/b ' ] ||
    fail "--add: $added"
grep -q '^folder  *2 2026-01-02 03:04:05 new$' <<<"$added" || fail "--add: a new folder: $added"
refuse "folder/file is already in the image" --version 1 --add "folder/file=$tmp/added" "$tree" "$tmp/refused.img"
refuse "folder is already in the image" --version 1 --add "folder=$tmp/added" "$tree" "$tmp/refused.img"
refuse "link is already in the image" --version 1 --add "link/a=$tmp/added" "$tree" "$tmp/refused.img"
refuse "a is already in the image" --version 1 --add "a=$tmp/added" --add "a=$tmp/added" "$tree" "$tmp/refused.img"
refuse "$tmp/none isn't a file" --version 1 --add "a=$tmp/none" "$tree" "$tmp/refused.img"
for wrong in "a" "=$tmp/added" "/a=$tmp/added" "a//b=$tmp/added" "../a=$tmp/added"; do
    refuse "not like lib/name=FILE" --version 1 --add "$wrong" "$tree" "$tmp/refused.img"
done

# What the Nano's build uses.
echo '#define VERSION "1.0"' >"$tmp/version.h"
"$make_rom" --version-from "$tmp/version.h" --max-size "$(printf '0x%x' "$size")" \
    --header "$tmp/table.h" "$tree" "$tmp/from-header.img" || fail "can't pack as the Nano's build does"
cmp "$good" "$tmp/from-header.img" || fail "--version-from gives another image"
crc=$(od -An -tx4 --endian=little -j60 -N4 "$good" | tr -d ' ')
grep -q "^#define ROM_TABLE_CRC 0x${crc}u$" "$tmp/table.h" || fail "--header: $(cat "$tmp/table.h")"
echo '#define OTHER "1.0"' >"$tmp/version.h"
refuse "version.h: has no VERSION" --version-from "$tmp/version.h" "$tree" "$tmp/refused.img"

# ---- Bad images ----

# change FILE OFFSET BYTES: BYTES as printf's.
change() { printf "$3" | dd of="$1" bs=1 seek="$2" conv=notrunc status=none; }

: >"$tmp/empty.img"
head -c 63 "$good" >"$tmp/short.img"
head -c $((size - 1)) "$good" >"$tmp/cut.img"
head -c 100 "$good" >"$tmp/cut-table.img"
head -c 5000 /dev/zero >"$tmp/zeros.img"
tr '\0' '\377' <"$tmp/zeros.img" >"$tmp/blank.img"
for _ in {1..20}; do echo 'This is only a text.'; done >"$tmp/text.img"
for name in format table header sizes content; do cp "$good" "$tmp/$name.img"; done
change "$tmp/format.img" 4 '\2'
change "$tmp/table.img" 70 '\x55'
change "$tmp/header.img" 30 'x'
change "$tmp/sizes.img" 12 '\xff\xff\xff\xff'
change "$tmp/content.img" $((size - 5)) 'X' # in the file, or in the link's target
for name in cut table content; do
    refuse damaged --list "$tmp/$name.img"
done
refuse "not an image" --list "$tmp/text.img"

# All the emulators run at once: with the thread checks each one takes a second to end.
declare -A pids

# start NAME OPTION...: runs an emulator.
start() {
    "$emulator" --dir "$tmp/$1.dir" --no-net-clock --no-init "${@:2}" >"$tmp/$1.log" 2>&1 <&0 &
    pids[$1]=$!
}

# wait_for NAME TEXT: until its output has the text.
wait_for() {
    for _ in $(seq 1200); do
        grep -qF "$2" "$tmp/$1.log" && return
        sleep 0.05
    done
    fail "$1: no \"$2\" in: $(cat "$tmp/$1.log")"
}

# says NAME TEXT: the module rom gave this error, and the kernel started.
says() {
    wait_for "$1" 'kernel: started'
    grep -qF "rom: ERROR: $2" "$tmp/$1.log" || fail "$1: no \"$2\" in: $(cat "$tmp/$1.log")"
}

output=$(timeout 60 "$emulator" --dir "$tmp/missing.dir" --rom "$tmp/none.img" 2>&1)
[ $? -eq 1 ] || fail "a missing image: the emulator didn't end with 1"
[[ $output == *"cannot use $tmp/none.img as the image of /rom: No such file"* ]] ||
    fail "a missing image: $output"
output=$(timeout 60 "$emulator" --dir "$tmp/missing.dir" --rom "$tmp" 2>&1)
[[ $output == *"as the image of /rom: not an ordinary file"* ]] || fail "a folder: $output"

for name in empty short cut cut-table zeros blank text format table header sizes other-version; do
    start $name --rom "$tmp/$name.img"
done
# An emulator without its usual image.
mkdir "$tmp/alone"
cp "$emulator" "$tmp/alone/emulator"
emulator=$tmp/alone/emulator start alone

# With kshell open, and a pipe as its keyboard.
open_kshell() {
    mkfifo "$tmp/$1.keys"
    exec {keys[$2]}<>"$tmp/$1.keys"
    start "$1" "${@:3}" <&"${keys[$2]}"
}
open_kshell usual 0
open_kshell content 1 --rom "$tmp/content.img"

says empty "that isn't an image of /rom: it is too short"
says short "that isn't an image of /rom: it is too short"
says cut "the image is damaged: its end is missing"
says cut-table "the image is damaged: its end is missing"
says zeros "the image is blank (on the Nano: run make nano-flash)"
says blank "the image is blank (on the Nano: run make nano-flash)"
says text "that isn't an image of /rom"
says format "the image has another format"
says table "the image is damaged: its table is wrong"
says header "the image is damaged: its table is wrong"
says sizes "the image is damaged: its sizes are wrong"
says alone "there is no image (on the Nano: run make nano-flash)"

wait_for other-version 'kernel: started'
grep -q 'rom: 3 files, .* version 2.0$' "$tmp/other-version.log" || fail "not the image given"
for name in usual content; do
    wait_for $name 'kernel: started'
    grep -q 'rom: ERROR' "$tmp/$name.log" && fail "$name: an error at the start"
    kill -QUIT "${pids[$name]}"
    wait_for $name 'kshell> '
done
grep -qE 'rom: [0-9]+ files?, [0-9]+ bytes, version ' "$tmp/usual.log" || fail "no line of rom"
grep -q 'rom: warning' "$tmp/usual.log" && fail "a warning with the build's own image"
grep -qE "rom: warning: the image is of version 1.0, and the kernel of [^ ]+$" \
    "$tmp/content.log" || fail "no warning about the version"

echo 'do rom verify' >&"${keys[0]}"
echo 'do rom verify' >&"${keys[1]}"
wait_for usual ', all good'
wait_for content 'damaged'
echo exit >&"${keys[0]}"
echo exit >&"${keys[1]}"

kill -INT "${pids[@]}"
for name in "${!pids[@]}"; do
    wait "${pids[$name]}" || fail "$name didn't end well"
done

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
