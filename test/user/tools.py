"""The tools of /rom/bin (programs/tools.mk), such as ls and grep. Most are compared with the same sources compiled for the
PC's own Linux: each line of a table runs there and here, with sh -c, and must give the same. The board has only test_smoke. Those that copy,
find and pack files are in tools-files.py."""
import os
import re
import subprocess
import tempfile
import time
from pathlib import Path

from pc_link import WRITE
from pc_link.library import ROOT
from pc_link.user_test import check, not_threads, only_emulator, soon

SH = "/rom/bin/sh"
LINUX_TOOLS = ROOT / os.environ.get("BUILD", "build/pc") / "tools-linux"
VARIABLES = {"LC_ALL": "C.UTF-8", "TZ": "UTC", "WORD": "a word"}
LINUX_S = 60

# In the folder where the lines of each table run, one after the other: what a line changes stays for the next ones.
FILES = {
    "letters": b"b\na\nc\na\na\n",
    "words": b"the quick brown fox\njumps over\n\nthe lazy dog\n",
    "table": b"3:cherry:red\n1:apple:green\n20:banana:yellow\n1:fig:blue\n",
    "left": b"1 one\n2 two\n4 four\n",
    "right": b"1 ein\n3 drei\n4 vier\n",
    "numbers": b"10\n9\n100\n-1\n2.5\n9\n",
    "tabs": b"a\tb\tc\n\tindented\n        eight\n",
    "accents": "é à ü\nação\nÉcole\n".encode(),
    "no-end": b"first\nlast without an end",
    "long": b"0123456789 " * 12 + b"\n",
    "bytes": bytes(range(256)),
    "empty": b"",
}


class Differs:
    """A line whose answer here isn't Linux's, on purpose."""

    def __init__(self, line, output, result=0, error=False):
        self.line, self.answer = line, (output.encode(), result, error)


# The lines of a table are one script, since each start from the PC takes ten times as long as one from sh. This comes after
# each line, in both outputs.
MARK = "@@ end"


def make_script(lines):
    return "".join(f"{line}\necho '{MARK}' $?\necho '{MARK}' >&2\n" for line in lines)


def read_answers(lines, output, error):
    """(what it wrote, its result, whether it wrote an error) for each line."""
    outputs = re.split(f"{MARK} (\\d+)\n".encode(), output)
    errors = error.split(f"{MARK}\n".encode())
    check(len(outputs) == 2 * len(lines) + 1 and len(errors) == len(lines) + 1,
          f"{len(outputs) // 2} answers for {len(lines)} lines:\n{output[-500:]}\n{error[-500:]}")
    return [(outputs[2 * i], int(outputs[2 * i + 1]), bool(errors[i])) for i in range(len(lines))]


def run_on_linux(lines, folder):
    done = subprocess.run(
        ["/bin/sh", "-c", make_script(lines)], cwd=folder, env={**VARIABLES, "PATH": str(LINUX_TOOLS)}, umask=0o022,
        stdin=subprocess.DEVNULL, capture_output=True, timeout=LINUX_S)
    return read_answers(lines, done.stdout, done.stderr)


def read_all(stream):
    data = b""
    while (piece := stream.read(seconds=soon())) is not None:
        data += piece
    return data


def run_here(computer, line, folder="/tmp", **variables):
    """What it wrote, its result, and what it wrote as errors."""
    program = computer.start_program(SH, "-c", line, folder=folder, pipes=("output", "error"),
                                     env={**VARIABLES, "PATH": "/rom/bin", **variables})
    output, error = read_all(program.output), read_all(program.error)
    return output, program.wait(soon()).result, error


def compare(computer, *lines):
    """Runs all of them, and then fails if any differs. The texts of errors aren't compared: strerror has other words."""
    wrong = []
    texts = [line.line if isinstance(line, Differs) else line for line in lines]
    computer.make_folder("/tmp/work")
    with tempfile.TemporaryDirectory() as linux:
        for name, data in FILES.items():
            computer.write_file(f"/tmp/work/{name}", data)
            Path(linux, name).write_bytes(data)
        all_there = run_on_linux(texts, linux)
    computer.write_file("/tmp/script", make_script(texts).encode())
    output, _, _ = run_here(computer, f"{SH} /tmp/script 2>/tmp/errors", "/tmp/work")
    all_here = read_answers(texts, output, computer.read_file("/tmp/errors"))
    for line, text, here, there in zip(lines, texts, all_here, all_there):
        expected = line.answer if isinstance(line, Differs) else there
        if here != expected:
            wrong.append(f"{text}\n    here:  {here}\n    there: {there}")
        elif line is not text and here == there:
            wrong.append(f"{text}\n    no longer differs")
    check(not wrong, f"{len(wrong)} of {len(lines)} differ:\n" + "\n".join(wrong))


def says(computer, line, output, result=0, error=b"", folder="/tmp", **variables):
    """For what depends on the computer: output is a regular expression."""
    found = run_here(computer, line, folder, **variables)
    check(re.fullmatch(output.encode(), found[0]) and found[1] == result and re.fullmatch(error, found[2]), f"{line}: {found}")


def program_numbers(computer):
    with computer.open_database("/proc") as programs:
        return {int(name) for name in programs.keys() if name.isdigit()}


def leaves_nothing(computer, line, result=0, folder="/tmp", **variables):
    """Runs the line, which must write nothing, in a sh that then waits for more, and fails unless that sh is soon the
    only new program. Soon, not at once: a parent hears that a program ended just before /proc stops listing it. And not
    with "ls /proc | wc -l" before and after, where ls may list with or without wc, which starts after it."""
    before = program_numbers(computer)
    sh = computer.start_program(SH, folder=folder, pipes=("input", "output"),
                                env={**VARIABLES, "PATH": "/rom/bin", **variables})
    sh.input.write(f"{line}\necho $?\n".encode())
    written = sh.wait_output("\n", soon())
    check(written == f"{result}\n", f"{line}: {written!r}")
    limit = time.monotonic() + soon()
    while (new := program_numbers(computer) - before) != {sh.number}:
        check(time.monotonic() < limit, f"{line}: sh is {sh.number}, and the new programs are {sorted(new)}")
        time.sleep(0.02)
    sh.input.close()
    sh.wait(soon())


# ---- Texts ----

@only_emulator
@not_threads
def test_whole_texts(computer):
    compare(
        computer,
        "cat letters words", "cat empty", "cat no-end", "cat -u accents", "cat letters | cat - words", "cat none letters",
        "cat -x", "cat bytes | cksum", "cat <letters",
        "cksum letters words bytes", "cksum empty", "cksum <words", "cksum none", "cksum -x",
        "md5sum letters empty bytes", "md5sum <letters", "md5sum letters words >sums; md5sum -c sums", "md5sum none",
        "sha1sum letters empty bytes", "sha1sum letters >sums; sha1sum -c sums",
        "echo '00000000000000000000000000000000  letters' | md5sum -c",
        "sha256sum letters empty bytes", "sha256sum bytes >sums; sha256sum -c sums", "sha256sum none",
        "sha512sum letters empty bytes", "sha512sum bytes >sums; sha512sum -c sums", "sha512sum -x",
        "cmp letters letters", "cmp letters words", "cmp -l letters words", "cmp -s letters words", "cmp no-end letters",
        "printf 'b\\na\\n' | cmp letters", "printf 'b\\na\\n' | cmp letters -", "cmp letters none",
        "wc letters words accents", "wc -l words", "wc -w words", "wc -c accents", "wc -m accents", "wc empty", "wc no-end",
        "wc <words", "wc -lw words", "wc none", "wc -x",
        "rev letters words", "rev accents", "rev no-end", "rev empty", "rev none",
        "od bytes", "od -b words", "od -d words", "od -o words", "od -s bytes", "od -x bytes", "od -A d words", "od -A x words",
        "od -A n words", "od -A q words", "od -t x1 words", "od -A n -t x1 accents", "od -t x1z words", "od -t c accents",
        "od -t a bytes", "od -t d2 words", "od -t u4 words", "od -t o1 -t x1 words", "od -t x1c words", "od -j 4 words",
        "od -N 5 -t c words", "od -N 5 words", "od -E -x words", "od -e -x words", "od -t xC words", "od -t xS words",
        "od -t dI words", "od -v bytes", "od empty", "od none", "od <letters", "od letters words",
        "strings bytes", "strings -n 10 bytes", "strings -t d bytes", "strings -t x words", "strings -a words", "strings none",
        "strings empty",
        "uuencode letters out", "uuencode bytes out", "uuencode -m bytes out", "uuencode out <accents", "uuencode none out",
        "uuencode bytes copy >coded; uudecode coded; cmp bytes copy", "uuencode -m bytes copy >coded; uudecode -m coded; cmp bytes copy",
        "uuencode letters x | uudecode -o other; cat other", "uuencode letters x | uudecode -o -", "uudecode words",
        "uuencode empty x | uudecode -o other; wc -c other")


@only_emulator
@not_threads
def test_parts_of_texts(computer):
    compare(
        computer,
        "head words", "head -n 2 words", "head -2 words", "head -n 1 words letters", "head empty", "head -n 5 no-end",
        "head -n x words", "head none", "head -n 2 <words", "yes | head -n 3", "yes no | head -n 2",
        "tail words", "tail -n 2 words", "tail -2 words", "tail -n +2 words", "tail -c 5 words", "tail -c +40 words",
        "tail -m 3 accents", "tail -m +3 accents", # Here each line goes at once to what isn't a file, and there the names come after the texts.
        Differs("tail -n 1 words letters", "==> words <==\nthe lazy dog\n\n==> letters <==\na\n"), "tail empty", "tail -n 1 no-end", "tail none",
        "tail -n 2 <words", "cat words | tail -n 1", "tail -n x words",
        "cut -b 1-3 words", "cut -b 2 words", "cut -b 3- words", "cut -b -2,5-6 words", "cut -c 1,3 accents", "cut -b 1 -n accents",
        "cut -d : -f 2 table", "cut -d : -f 1,3 table", "cut -d : -f 2- table", "cut -f 2 tabs", "cut -d ' ' -f 3 words",
        "cut -d ' ' -f 3 -s words", "cut -d é -f 1 accents", "cut -c 2 empty", "cut -c 2- no-end", "cut -c 0 words", "cut -c 1 none",
        "cut words",
        "fold long", "fold -w 30 long", "fold -30 long", "fold -s -w 25 long", "fold -b -w 3 accents", "fold -w 3 accents",
        "fold -w 10 tabs", "fold empty", "fold -w 4 no-end", "fold -w 0 long", "fold none",
        "split -l 2 letters; cat xaa; cat xab; cat xac", "split -b 20 words part; cat partaa; cat partac", "split -l 1 -a 3 left p; cat paac",
        "split -d -l 2 letters n; cat n00; cat n02", "split -b 1k long big; wc -c bigaa", "split none", "split -l 2 <left; cat xab",
        "split -l 1 -a 1 bytes; echo $?", "split empty nothing; cat nothingaa",
        "grep a letters", "grep -n a letters", "grep -c a letters", "grep -v a letters", "grep -i THE words", "grep -l a letters words",
        "grep -q a letters", "grep none letters", "grep -x a letters", "grep -w over words", "grep -w ove words", "grep -h a letters words",
        "grep -H a letters", "grep a letters words", "grep -s a none", "grep a none", "grep '^t.*[gx]$' words", "grep '\\(a\\).*\\1' table",
        "grep -E 'fox|dog' words", "grep -E 'r{2}' table", "grep -F . numbers", "grep -F -x 9 numbers", "grep -e fox -e dog words",
        "printf 'fox\\ndog\\n' >patterns; grep -f patterns words", "grep '' empty", "grep without no-end", "grep '^$' words",
        "grep '[' words", "grep é accents", "grep -i É accents", "grep '^.ç' accents", "grep '^[éÉ]' accents", "grep -w à accents",
        "grep '[[:upper:]]' accents", "grep -c . <words", "echo på | grep -w på", "grep -x words", "grep -E 'a+(b|n)a' table",
        "grep -vn a letters", "grep -ci THE words")


@only_emulator
@not_threads
def test_changed_texts(computer):
    compare(
        computer,
        "tr a-z A-Z <words", "tr abc xy <letters", "tr -d aeiou <words", "tr -s a <letters", "tr -s '\\n' <words", "tr -cd 'a\\n' <letters",
        "tr -c 'a-z\\n' _ <words", "tr '[:lower:]' '[:upper:]' <accents", "tr '[:upper:]' '[:lower:]' <accents", "tr éà ea <accents",
        "tr -d é <accents", "tr -C '[:alpha:]\\n' - <accents", "tr '\\012' ' ' <letters", "tr -ds a b <letters", "tr a b <empty",
        "tr a b <no-end", "tr", "tr a", "tr -d '[:digit:]' <table", "tr '[:space:]' _ <tabs", "tr -d '[:upper:]' <accents",
        "tr '[a*3]' xyz <letters", "tr z-a b <letters",
        "expand tabs", "expand -t 4 tabs", "expand -i tabs", "expand -i -t 4 tabs", "expand -t 2,5,9 tabs", "expand empty", "expand -t 0 tabs",
        "expand none", "expand <tabs", "printf 'é\\tb\\n' | expand",
        "unexpand tabs", "unexpand -a tabs", "unexpand -t 4 tabs", "expand tabs | unexpand -a -t 4", "unexpand empty", "unexpand none",
        "printf 'a       b\\n' | unexpand -a", "unexpand <tabs",
        "nl words", "nl -b a words", "nl -b n words", "nl -b pdog words", "nl -n ln words", "nl -n rz -w 3 words", "nl -n rn words",
        "nl -s : words", "nl -v 10 -i 5 words", "nl -l 2 -b a words", "nl empty", "nl no-end", "nl none", "nl <words", "nl -n xx words",
        "printf '\\\\:\\\\:\\\\:\\nhead\\n\\\\:\\\\:\\nbody\\n\\\\:\\nfoot\\n' | nl -h a -f a", "printf '\\\\:\\\\:\\nbody\\n' | nl -p", "nl -d xy words",
        "paste left right", "paste -d : left right", "paste -s letters", "paste -s -d ',;' letters", "paste -d '\\n' left right",
        "paste - - <letters", "paste letters empty", "paste no-end letters", "paste none", "paste -d é left right", "paste letters",
        "cols words", "cols -c 20 letters", "cols -c 40 accents", "cols empty", "cols none", "cols -c 0 letters", "cols <letters",
        "sed s/a/x/ letters", "sed s/o/0/g words", "sed s/o/0/2 words", "sed -n s/quick/slow/p words", "sed -n 2p words", "sed 2d words",
        "sed '2,3d' words", "sed '/quick/d' words", "sed '/quick/,/^$/d' words", "sed '$d' words", "sed -n '$p' no-end", "sed 2q words",
        "sed -n = letters", "sed 'y/abc/xyz/' letters", "sed 's/\\(.\\)\\(.\\)/\\2\\1/' words", "sed 's/[a-z]*/<&>/' words",
        "sed -E 's/(quick|lazy) /[\\1]/' words", "sed -r 's/(.)$/\\1\\1/' letters", "sed -e s/a/b/ -e s/b/c/ letters", "sed '2!d' words",
        "sed -n '/the/{s/the/THE/;p;}' words", "sed 'N;s/\\n/+/' letters", "sed -n 'H;${x;s/\\n/,/g;p;}' letters", "sed G left",
        "sed ':a;N;$!ba;s/\\n/ /g' left", "sed -n l tabs", "sed 's/é/e/;s/ç/c/' accents", "sed 's/./_/2' accents",
        "printf '2i\\\\\\nbefore\\n' >script; sed -f script letters", "printf '2a\\\\\\nafter\\n3c\\\\\\nnew\\n' >script; sed -f script letters",
        "sed 'r left' no-end", "sed -n '/a/w found' letters; cat found", "sed 's/a/b' letters", "sed Z letters", "sed p none",
        "sed p empty", "sed s/first/x/ no-end", "sed 's,a,/,' <letters", "sed 's/a/x/;ta;s/b/y/;:a' letters", "sed '1~2d' letters",
        "sed -n '2{p;q;}' words letters", "sed 'n;d' letters", "sed 's/o/0/3g' words", "sed '/a/b;s/^/>/' letters", "sed D words", "sed -n 'P;D' words",
        "tee copy <letters; cat copy", "tee -a copy <left; cat copy", "tee -i one two <left; cmp one two", "echo a | tee none/none",
        "sponge letters <left; cat letters", "sort numbers | sponge numbers; cat numbers", "sponge")


@only_emulator
@not_threads
def test_orders(computer):
    compare(
        computer,
        "sort letters", "sort -r letters", "sort -u letters", "sort -n numbers", "sort -nr numbers", "sort numbers", "sort -c letters",
        "sort -c left", "sort -C letters", "sort -t : -k 2 table", "sort -t : -k 1n table", "sort -t : -k 1,1n -k 2,2r table",
        "sort -t : -k 2.2,2.3 table", "sort -t : -k 1nr table", "sort -f accents", "sort accents", "sort -b tabs", "sort -d words", "sort -i bytes | cksum",
        "sort -o out letters; cat out", "sort -m left right", "sort empty", "sort no-end letters", "sort none",
        "sort <numbers", "sort -u -n numbers", # Which of the equal ones stays isn't said.
        Differs("sort -t : -u -k 1,1 table", "1:fig:blue\n20:banana:yellow\n3:cherry:red\n"), "sort -k x letters", "sort letters words numbers",
        "sort -t é accents",
        "uniq letters", "sort letters | uniq", "sort letters | uniq -c", "sort letters | uniq -d", "sort letters | uniq -u",
        "uniq -f 1 left", "uniq -s 2 table", "uniq -c letters out; cat out", "uniq empty", "uniq no-end", "uniq none", "uniq -x",
        "sort letters >sorted; comm sorted left", "comm -12 sorted sorted", "comm -3 left right", "comm -1 left right", "comm -23 left right",
        "comm -13 left right", "comm left empty", "comm left none", "comm left", "comm - right <left",
        "join left right", "join -a 1 left right", "join -a 2 left right", "join -v 1 left right", "join -v 2 left right",
        "join -a 1 -a 2 -e - -o 0,1.2,2.2 left right", "join -o 1.1,2.2 left right", "join -1 1 -2 1 left right", "join -t : left right",
        "join -1 2 -2 2 left right", "join left empty", "join left none", "join left", "join - right <left", "sort -t : table | join -t : - table",
        "printf 'a b\\nb c\\nd d\\n' | tsort", "printf 'a b\\nb a\\n' | tsort", "tsort empty", "printf 'a b c\\n' | tsort", "tsort none")


# ---- Calculating, and editing ----

@only_emulator
@not_threads
def test_calculations(computer):
    compare(
        computer,
        "expr 1 + 2", "expr 2 '*' 3 + 4", "expr 2 '*' '(' 3 + 4 ')'", "expr 7 / 2", "expr 7 % 4", "expr 3 - 5", "expr 1 / 0", "expr 0",
        "expr a = a", "expr a '<' b", "expr 10 '>' 9", "expr 1 '!=' 1", "expr 2 '>=' 2", "expr 2 '<=' 1", "expr '' '|' b", "expr a '&' 0",
        "expr abcde : 'b.*'", "expr abcde : 'a\\(.*\\)d'", "expr abcde : 'abc'", "expr ação : '.*'", "expr 1 +", "expr", "expr a + 1",
        "expr 9223372036854775807 - 1", "expr -5 % 3",
        "seq 5", "seq 2 5", "seq 1 2 9", "seq 5 -2 0", "seq -s , 4", "seq -w 8 11", "seq -f %03g 3", "seq 0 .1 .5", "seq 1.5 3", "seq -f '<%.2f>' 2",
        "seq 5 1", "seq x", "seq", "seq 1 0 2", "seq -1 1", "seq -f %d 3", "seq -w .5 .25 1.5", "seq 100000 | cksum", "seq 1000000 1000002",
        "env printf '%s-%s\\n' a b c", "env printf '%d %i %u %x %X %o\\n' 10 -11 12 255 255 8", "env printf '%5d|%-5d|%05d\\n' 42 42 42",
        "env printf '%c%c\\n' abc def", "env printf '%.2f %e %g\\n' 3.14159 31415.9 0.0001", "env printf '%b' 'a\\tb\\n'", "env printf 'a\\x41\\101\\n'",
        "env printf '%%\\n'", "env printf '%s\\n'", "env printf '%d\\n' \"'a\"", "env printf '%d\\n' 0x1f", "env printf '%d\\n' 010", "env printf '%d\\n' x",
        "env printf", "env printf '%000' a", "env printf '%+04d %+4d ' 1 2 3 -400", "env printf '%*d|%.*s|\\n' 5 42 2 abc", "env printf '%s\\n' é",
        "env printf '%5s|\\n' é", "env printf '%a %G %E\\n' 1 1e20 2.5", "env printf 'no end'", "env printf '%q' a", "env printf '%b\\n' 'a\\cb'", "env printf '%u\\n' -1",
        "env printf '%.3s|%10.2s|\\n' abcdef abcdef", "env printf '%d\\n' 9223372036854775807",
        "cal 1 2026", "cal 2 2024", "cal 9 1752", "cal -m 1 2026", "cal -s 1 2026", "cal -f 3 1 2026", "cal -3 1 2026", "cal -n 4 11 2026",
        "cal -y 2026", "cal 2026", "cal -c 2 -n 2 1 2026", "cal 13 2026", "cal 1 0", "cal -x",
        "echo 2 3 + p | dc", "echo '10k 1 3 / p' | dc", "echo '2 500^ p' | dc", "echo '100k 2 v p' | dc", "echo '16o 255 p 16i FF p' | dc", "echo '2o 10 p' | dc",
        "echo '[42p]x' | dc", "echo '[1+ d p d 5 >a]sa 0 lax' | dc", "echo '1 2 3 f c z p' | dc", "echo '17 5 ~ f' | dc", "echo '_7 2 % p 7 _2 / p' | dc",
        "echo '5 :a 1 2 :a 2 ;a p' | dc", "echo '[a text]P 65P' | dc", "echo '3 4 r f d * p' | dc", "echo '1 0 / p' | dc", "echo p | dc", "echo '5 sa la Sa La p' | dc",
        "echo '12.345 X p 12.345 Z p' | dc", "echo '40 k 2 _3 ^ p' | dc", "echo '5 p' >sum; dc sum", "dc none", "echo '? p' | dc", "echo '[q]sa 3 lax 4p' | dc",
        "echo '22k _.1755705045849462583368 .618033988749894848204/p' | dc", "dc empty", "dc -x")


@only_emulator
@not_threads
def test_ed(computer):
    def ed(commands, arguments="-s letters"):
        text = commands.replace("\\", "\\\\").replace("\n", "\\n").replace("'", "'\\''")
        return f"printf '{text}\\n' | ed {arguments}"

    compare(
        computer,
        ed(",p\nq"), ed("2p\n$p\nq", "letters"), ed(",n\nq"), ed(",l\nq", "-s tabs"), ed("=\n.=\nq"), ed("2d\n,p\nQ"), ed("1,2d\n,p\nu\n,p\nQ"),
        ed("2a\nnew\nlines\n.\n,p\nQ"), ed("2i\nbefore\n.\n,p\nQ"), ed("2c\nother\n.\n,p\nQ"), ed("1m$\n,p\nQ"), ed("1,2t$\n,p\nQ"), ed("1,3j\n,p\nQ"),
        ed(",s/a/x/\n,p\nQ"), ed(",s/o/0/g\n,p\nQ", "-s words"), ed("1s/\\(quick\\) \\(brown\\)/\\2 \\1/p\nQ", "-s words"), ed("s/$/!/\np\nQ"),
        ed("g/a/d\n,p\nQ"), ed("v/a/d\n,p\nQ"), ed("g/a/s/a/A/\\\np\n,p\nQ"), ed("g/^$/d\n,p\nQ", "-s words"), ed("/fox/p\n//p\n?dog?p\nQ", "-s words"),
        ed("2ka\n'ap\nQ"), ed("2,3w part\nQ") + "; cat part", ed("$a\nmore\n.\nw\nq") + "; cat letters", ed("r left\n,p\nQ"), ed("2r left\n,p\nQ"),
        ed("e words\n,p\nQ"), ed("f\nf other\nf\nQ"), ed("a\ntext\n.\nq\nq", "-s empty"), ed("z\nQ"), ed("H\nx\nQ"), ed("h\nQ"), ed("10p\nQ"),
        ed("P\np\nQ"), ed("a\nfirst\n.\nw made\nQ", "-s") + "; cat made", ed("q", "none"), ed("1p\nQ", "-p :: letters"), ed("2;+1p\nQ"), ed("p\n-1,$p\nQ"),
        ed("!echo from a shell\nQ"), ed("r !echo from a shell\n$p\nQ"), ed("1,2w !cat\nQ"), ed("1s/é/e/p\nQ", "-s accents"), ed("W part\nQ") + "; cat part",
        ed(",p\nq", "-s no-end"), ed("E left\n,p\nq"))


@only_emulator
@not_threads
def test_ex(computer):
    """vi without a screen. What it does with one: vi.py."""
    def ex(commands, arguments="letters"):
        text = commands.replace("\\", "\\\\").replace("%", "%%").replace("\n", "\\n").replace("'", "'\\''")
        return f"printf '{text}\\n' | vi -s -e {arguments}"

    compare(
        computer,
        ex("%p\nq"), ex("2p\n$p\nq"), ex("2d\n%p\nq!"), ex("2,3d\n%p\nu\n%p\nredo\n%p\nq!"), ex("%s/a/x/\n%p\nq!"), ex("%s/o/0/g\n%p\nq!", "words"),
        ex("1s/(quick) (brown)/\\2 \\1/\np\nq!", "words"), ex("1s/é/e/\np\nq!", "accents"), ex("g/a/d\n%p\nq!"), ex("g!/a/d\n%p\nq!"), ex("v/a/d\n%p\nq!"),
        ex("g/a/s/a/xx/\n%p\nq!"), ex("g/^$/d\n%p\nq!", "words"), ex("/fox/p\n/lazy/p\n?dog?p\nq!", "words"), ex("2a\nnew é\nlines\n.\n%p\nq!"), ex("1i\nbefore\n.\n%p\nq!"),
        ex("2c\nother\n.\n%p\nq!"), ex("2y\n$pu\n%p\nq!"), ex("2d a\n$pu a\n%p\nq!"), ex("2ka\n'ap\n'a,$p\nq!"), ex("m\nq"), ex("2=\n=\nq"), ex("99p\nq"), ex("none\nq"),
        # Files. The first change after opening counts too, which it didn't in neatvi.
        ex("2w part\nq") + "; cat part", ex("$a\nmore\n.\nw\nq") + "; cat letters", ex("s/b/z/\nq\n1p\nq!") + "; cat letters", ex("r left\n%p\nq!"), ex("1r left\n%p\nq!"),
        ex("s/b/z/\nwq") + "; cat letters", ex("s/z/b/\nx") + "; cat letters", ex("e words\n%p\nq"), ex("n\n1p\nq", "letters words"), ex("%p\nq", "none"), ex("a\nmade\n.\nw\nq", "made") + "; cat made",
        ex("%p\nw copied\nq", "no-end") + "; cmp no-end copied", ex("w copied\nq", "long") + "; cmp long copied", ex("w none/none\nq"), ex("b\nq", "letters words"),
        ex("s/b/z/\ne words\ne! words\n1p\nq"), "echo 1d >script; echo %p >>script; " + ex("so script\nq!"), ex("f\nq"), ex("cd /\nq"),
        # Commands of the shell, and filters. Sorted where Linux keeps vi's own lines until its end.
        ex("!echo from a shell\nq") + " | sort", ex("%!sort\n%p\nq!"), ex("1,2!tr a-z A-Z\n%p\nq!"), ex("r !echo a\n%p\nq!"), ex("r !echo a | tr a b\n%p\nq!"), ex("w !cat\nq") + " | sort", ex("2w !tr a b\nq") + " | sort",
        ex("%!cat - words | sort | uniq\n%p\nq!"), ex("!echo % >made\nq") + "; cat made", ex("%!true\n%p\nq!"), ex("%!none\n%p\nq!") + " | wc -l", ex("rx a echo in a\npu a\n%p\nq!"),
        "seq 30000 >many; " + ex("%!sort -rn\n1p\n$p\nw\nq", "many") + "; cksum many", ex("%!cat\n$p\nw\nq", "many") + "; cksum many", ex("w !head -n 1\nq", "many") + " | sort",
        # What is left out.
        ex("rk a none\nq"), ex("lsp none\nq"), ex("lspg\nq"), ex("lspf\nq"), ex("lspd a\nq"),
        "env EXINIT='1d | %p' vi -s -e letters </dev/null", "mkdir home; echo 2d >home/.neatvi; env HOME=home vi -s -e letters <script", "vi -h", "vi -x", "vi -s -e letters </dev/null")


# ---- Files ----

@only_emulator
@not_threads
def test_files(computer):
    compare(
        computer,
        "ls", "ls -1 letters words", "ls none", "ls -a", "mkdir folder; touch folder/inside folder/.hidden; ls folder", "ls -a folder", "ls -A folder",
        "ls -d folder", "ls -F", "ls -p", "ls -R", "ls -r", "ls -S letters long table", "touch -d 1999-01-02T03:04:05 left; touch -d 2001-01-01T00:00:00 right; ls -t left right",
        "ls -tr left right", "ls -U left", "ls -f folder | sort", "ls -q letters", "ls -l left right | tr -s ' ' | cut -d ' ' -f 1,2,5-9", "ls -ld folder | cut -c 1-4",
        "ls -lh long | tr -s ' ' | cut -d ' ' -f 5", "ls -lS left long | tr -s ' ' | cut -d ' ' -f 5", "ls -lu left | tr -s ' ' | cut -d ' ' -f 9", "ls -x",
        "ln -s left link; readlink link; ls -l link | cut -c 1; ls -F link; ls -L link; cat link", "ls -lL link | cut -c 1", "ls -H link", "readlink -n link", "readlink left", "readlink none",
        "readlink -f link | sed 's/.*[/]//'", "readlink -f folder/../link | sed 's/.*[/]//'", "ln -s none broken; cat broken", "ln -s left link", "ln -sf right link; readlink link",
        "ln -s ../left folder; cat folder/left", "ln -s one two three none", "ln",
        # The cards have no hard links.
        Differs("ln left hard", "", 1, True), Differs("ln -f left hard", "", 1, True), "rm -f hard",
        "mkdir folder", "mkdir a/b/c", "mkdir -p a/b/c; ls -R a", "mkdir -p a/b", "mkdir -m 755 mode; ls -ld mode | cut -c 1-10", "mkdir left/x", "mkdir",
        "rmdir a", "rmdir a/b/c; ls a/b", "rmdir -p a/b; ls -d a", "rmdir none", "rmdir",
        "chmod +x letters; ls -l letters | cut -c 1-10", "chmod 644 letters; ls -l letters | cut -c 1-10", "chmod a=rx,u+w letters; ls -l letters | cut -c 1-10",
        "chmod -R 755 folder; ls -l folder/inside | cut -c 1-10", "chmod +q letters", "chmod +x none", "chmod -x letters; ls -l letters | cut -c 1-10", "chmod 755",
        "touch new; wc -c new", "touch -c none; ls none", "touch -t 200711121015 new; ls -l new | tr -s ' ' | cut -d ' ' -f 6-9", "touch -r left new; env test new -nt left; echo $?",
        "touch -t 0711121015.30 new; ls -l new | tr -s ' ' | cut -d ' ' -f 6-9", # There is only one date.
        Differs("touch -a -t 203001010000 new; ls -lu new | tr -s ' ' | cut -d ' ' -f 6-9", "Nov 12 2007 new\n"),
        "touch -m -d 2020-02-29T12:00:00Z new; ls -l new | tr -s ' ' | cut -d ' ' -f 6-9",
        "touch -T 86400 new; ls -l new | tr -s ' ' | cut -d ' ' -f 6-9", "touch -d yesterday new", "touch", "touch none/none",
        "install letters copied; cmp letters copied; ls -l copied | cut -c 1-10", "install -m 644 letters copied; ls -l copied | cut -c 1-10", "install -d x/y; ls x", "install letters words x; ls x",
        "install -D letters q/r/s; cat q/r/s", "install -t x left; cat x/left", "install none x", "install",
        "rm words; ls words", "rm none", "rm -f none", "rm x", "rm -r x; ls -d x", "rm -rf q a; ls", "rm -R folder; ls folder", "rm", "rm -f", "rm link; ls left", "unlink broken; ls broken", "unlink none", "unlink",
        "dd if=letters of=out; cmp letters out", "dd if=letters bs=2 count=2", "dd if=letters bs=1 skip=4", "dd ibs=3 obs=5 <letters", "dd if=letters of=out bs=1 seek=2 count=1 conv=notrunc; cat out",
        "dd if=letters conv=ucase", "dd if=letters conv=swab", "dd if=none", "dd bs=x", "dd if=letters bs=4 conv=sync | od -t c", "dd if=accents conv=lcase", "dd if=bytes bs=1k | cmp - bytes",
        "pathchk letters", "pathchk -p letters", "pathchk -p 'a b'", "pathchk -P ''", "pathchk -P -- -a", "pathchk none/none", "pathchk left/x", "pathchk",
        "sync", "sync x", "mktemp aXXXXXX | sed 's/^a......$/good/'", "mktemp -d dXXXXXX | sed 's/^d......$/good/'", "mktemp -u uXXXXXX | sed 's/^u......$/good/'", "mktemp -q none/XXXXXX", "mktemp none/XXXXXX", "mktemp short", "mktemp -p . | sed 's/[^/]*$/x/'")


@only_emulator
@not_threads
def test_conditions(computer):
    compare(
        computer, "mkdir folder; ln -s letters link; ln -s none broken; chmod +x words",
        *(f"env test {words}" for words in (
            "-f letters", "-f folder", "-d folder", "-d letters", "-e none", "-e letters", "-e broken", "-L link", "-h broken", "-L letters", "-s letters", "-s empty",
            "-r letters", "-w letters", "-x letters", "-x words", "-x folder", "-p letters", "-S letters", "-b letters", "-c /dev/null", "-c letters", "-u letters", "-g letters", "-k letters", "-t 1", "-n a", "-n ''", "-z ''", "-z a",
            "a", "''", "", "a = a", "a = b", "a != b", "1 -eq 01", "1 -ne 2", "2 -gt 1", "1 -gt 2", "1 -ge 1", "1 -lt 2", "2 -le 1", "x -eq 1", "! a", "! -f none", "! a = a", "a b", "a -q b",
            "a = b c d", "letters -ef link", "letters -ef words", "-1 -lt 0", "99999999999 -gt 1")),
        "touch -t 200001010000 old; env test old -ot letters", "env test old -nt letters", "env test letters -nt old",
        "env true", "env false", "env true a b", "env false --help")


# ---- bc ----

@only_emulator
@not_threads
def test_bc(computer):
    def bc(text, arguments=""):
        return f"printf '{text}\\n' | bc {arguments}".rstrip()

    compare(
        computer, bc("1+2"), bc("2^200"), bc("7/2"), bc("scale=5; 7/2; 1/3"), bc("7%%4; -7%%4"), bc("2*(3+4)-5"), bc("sqrt(2)"), bc("scale=20; sqrt(2)"), bc("length(12345); scale(1.234)"), bc("1.5*1.5"),
        bc("obase=16; 255; obase=2; 5"), bc("ibase=16; FF"), bc("a=5; a+1; a"), bc("a=1; a+=2; a; a*=5; a; a++; a; --a"), bc("a[3]=7; a[3]+1; a[2]"), bc("1<2"), bc("if (1<2) 5"), bc("if (2<1) 5\\n6"), bc("for (i=0; i<3; i++) i"),
        bc("i=0; while (i<3) { i; i=i+1 }"), bc("while (1) { i=i+1; if (i>3) break; i }"), bc('"text"; 5'), bc('print "a", 5'), bc("print 5"), bc("1/0"), bc("1/0\\n2+2"), bc("1+\\n2+2"), bc("(\\n3"), bc("abc"), bc("$"), bc("quit\\n5"), bc("1; quit; 5"),
        bc("define f(x) {\\nreturn (x*x)\\n}\\nf(5)"), bc("define f(n) {\\nauto r\\nif (n<2) return (1)\\nr=f(n-1)\\nreturn (n*r)\\n}\\nf(30)"), bc("define f() {\\n5\\n}\\nf()"), bc("return (1)"), bc("break"), bc("/* a comment */ 5"), bc(""), bc("1;2;3"),
        bc("scale=10; s(1); c(1); e(1); l(2); a(1)", "-l"), bc("4*a(1)", "-l"), bc("j(0,1)", "-l"), bc("scale", "-l"), bc("1+2", "-c"), bc("x=3; x^2", "-c"), bc("1", "-x"), bc("1+1", "-s"), bc("ab=5; ab+1", "-s"), Differs(bc("5", "-p none"), "", 143, True),  # SIGPIPE ends it: here that is SIGTERM.
       
        "echo '2+3' >sum; echo 4*5 | bc sum", "bc sum sum <empty", "bc none <empty", "echo 5 | bc none", "bc <empty", "echo '2^1000' | bc | cksum", "echo '2^200' | bc | cat", "echo 'quit' >sum; echo 5 | bc sum", "printf 5 | bc", "seq 100 | bc | cksum",
        "echo 1 + 1 | bc; echo 2 + 2 | bc", "echo '1+' | bc -p none")


@only_emulator
@not_threads
def test_bc_waits(computer):
    """Nothing of it is left when it ends, also after an error that ends it."""
    for line in ("echo 1 | bc", "bc none <a", "echo 1 | bc none", "echo quit | bc"):
        # The result isn't what is tested here: "true" gives each line the same.
        leaves_nothing(computer, f"{line} >b 2>c; true")


# ---- Others that start programs ----

@only_emulator
@not_threads
def test_starting(computer):
    compare(
        computer, "setsid echo a | cat", "setsid -f echo a b | cat", "setsid", "setsid -x", "setsid -f none", "setsid -f ./letters", "setsid -f false", "setsid /bin/sh -c 'sleep 1; echo later' | cat",
        "env time echo a", "env time false", "env time /bin/sh -c 'exit 7'", "env time none", "env time ./letters", "env time", "env time -p echo b", "env time -x", 
        # SIGPIPE ends yes: here that is SIGTERM, which sh tells of.
        Differs("echo 'env time yes 2>text; echo $? >code' >script; /bin/sh script | head -n 1; cat code; head -n 1 text", "y\n143\nCommand terminated by signal 15\n", 0, True),
       
        Differs("getconf PATH", "/bin\n"), "getconf NONE", "getconf", "getconf a b c", "getconf -x", "getconf _POSIX_PATH_MAX", "getconf CHAR_BIT", "getconf INT_MAX", "getconf LONG_MAX .", "getconf -v x INT_MAX", "getconf NAME_MAX none", "getconf _POSIX_ARG_MAX")
    times = rb"real \d+\.\d{6}\nuser 0\.000000\nsys 0\.000000\n"
    says(computer, "env time sleep 1", "", 0, times.replace(rb"\d+", b"1", 1))
    says(computer, "env time none", "", 127, rb"time: execvp none: .*\n" + times)
    says(computer, "getconf PATH_MAX /; getconf PAGESIZE", r"1024\n4096\n")


# ---- Colors ----

INK = {"folder": 4, "link": 6, "program": 2, "plain": 7}


def inks(computer, line, **variables):
    """The color of the first letter of each row, with the line in the terminal."""
    start = computer.start_program("/rom/bin/terminal", SH, "-c", line, folder="/tmp/colors", env={**VARIABLES, "PATH": "/rom/bin", **variables}, pipes=("error",))
    check(start.wait(soon()).result == 0, line)
    with computer.open_database("/dev/screen/settings") as settings:
        columns = settings["text_columns"]
    with computer.open_block("/dev/screen/text") as text:
        cells = text.read(0, 4 * columns * 20)
    rows = [cells[at:at + 4 * columns] for at in range(0, len(cells), 4 * columns)]
    found = {}
    for row in rows:
        letters = [(chr(int.from_bytes(row[i:i + 2], "little")), row[i + 2]) for i in range(0, len(row), 4)]
        words = "".join(letter for letter, _ in letters).split(" ->")[0].split()
        if words:
            at = "".join(letter for letter, _ in letters).index(words[-1])
            found[words[-1]] = letters[at][1]
    computer.change("screen.text_mode", "no")
    return found


@only_emulator
@not_threads
def test_colors(computer):
    computer.make_folder("/tmp/colors")
    says(computer, "mkdir folder; ln -s plain link; echo a >plain; echo a >program; chmod +x program", "", folder="/tmp/colors")
    for line in ("ls", "ls -l", "ls -d folder link plain program", "ls -F | cat; ls"):
        found = {name: ink for name, ink in inks(computer, line).items() if name in INK}
        check(found == INK, f"{line}: {found}")
    check(set(inks(computer, "ls | cat").values()) == {7}, "none in a pipe")
    check(set(inks(computer, "ls", NO_COLOR="1").values()) == {7}, "none with NO_COLOR")
    says(computer, "ls", "folder\nlink\nplain\nprogram\n", folder="/tmp/colors")
    check("null" in inks(computer, "ls /dev | grep null; ls /dev"), "/dev")


# ---- Names, variables, programs ----

@only_emulator
@not_threads
def test_names_and_programs(computer):
    compare(
        computer,
        "basename /a/b.c", "basename /a/b.c .c", "basename a/", "basename /", "basename ''", "basename .c .c", "basename", "basename a/ação", "basename a b c",
        "dirname /a/b.c", "dirname a", "dirname /", "dirname a/b/", "dirname ''", # POSIX allows both.
        Differs("dirname //a", "/\n"), "dirname", "dirname a/é/b",
        "env echo a b", "env echo -n a", "env echo", "env echo -- a", "env echo é", "env echo -x", "env echo 'a  b'",
        "env -i A=b C=d", "env -i", "env A=b printenv A", "env -u WORD printenv WORD", "env none", "env ./letters", "env -x", "env -i A=1 A=2", "env env env echo deep",
        "env A=b /bin/sh -c 'echo $A'",
        "printenv WORD", "printenv NONE", "printenv WORD TZ", "printenv WORD NONE", "env -i A=b /none", "printenv -x",
        "env pwd | sed 's/.*[/]//' | wc -l", "mkdir inside; cd inside; env pwd | sed 's/.*[/]//'; cd ..", "cd inside; env pwd -P | sed 's/.*[/]//'; cd ..", "cd inside; env pwd -L | sed 's/.*[/]//'; cd ..", "env pwd -x",
        "which ls | sed 's/.*[/]//'", "which none", "which ls none wc | sed 's/.*[/]//'", "which -a sort | sed 's/.*[/]//'", "which ./letters", "chmod +x letters; which ./letters", "which",
        "nohup echo a", "nohup none", "nohup", "nohup env false", "nohup ./words",
        "nice echo a", "nice -n 5 echo a", "nice none", "nice ./words", "nice", "nice -n x echo a", "nice env false", "renice", "renice -n 1", "renice -n x 1", "renice -n 1 x",
        "sleep 0", "sleep x", "sleep", "sleep -1", "env kill", "env kill -l 9", "env kill -l 15", "env kill -l 130", "env kill x", "env kill -s NONE 1", "env kill -l 2",
        "yes a b | head -n 2", "yes é | head -n 1", "tty", "tty x", "tty -s", "hostname a b", "whoami x", "logname x", "uname -x", "logger -x",
        "date -d 0", "date -u -d 0", "date -d 86399 +%H:%M:%S", "date -d 1700000000 '+%Y-%m-%d %j %U %a %b %y %p %I'", "date -d 0 +", "date -d x", "date +%Y +%m", "date -d 1700000000 +é%%", "date -d 4102444800 +%F",
        "date -d 951782400 '+%e %D %T %Z %s'", "date -x")


@only_emulator
@not_threads
def test_our_changes(computer):
    """The table can't see these, since they are in both (`grep -rn "Two of Hearts:" third_party/sbase`)."""
    says(computer, "printf 'ab\\n' | od -A n -t x1", r"\s+61\s+62\s+a\s+")
    says(computer, "printf 'ab\\n' | od -A n -t xCo1", r"\s+61\s+62\s+a\s+141\s+142\s+12\s+")


@only_emulator
@not_threads
def test_about_the_computer(computer):
    """What isn't the same on two computers, such as the date."""
    before = int(time.time())
    output, _, _ = run_here(computer, "date +%s")
    check(before - 2 <= int(output) <= time.time() + 2, f"{output} s, and here {before}")
    says(computer, "date", r"[A-Z][a-z]{2} [A-Z][a-z]{2} [ 123]\d \d\d:\d\d:\d\d UTC 20\d\d\n")
    says(computer, "date", r".* -03 20\d\d\n", TZ="<-03>3")
    says(computer, "cal", r"(?s).*Su Mo Tu We Th Fr Sa.*")
    says(computer, "whoami; logname", "user\nuser\n")
    says(computer, "hostname", "two-of-hearts\n")
    says(computer, "uname", "TwoOfHearts\n")
    says(computer, "tty", "not a tty\n", 1)
    says(computer, "nice -n 5 nice", "", 1, rb"usage: nice .*\n")
    says(computer, "mktemp", r"/tmp/tmp\.\w+\n")
    says(computer, "mktemp -d", r"/tmp/tmp\.\w+\n")
    says(computer, "du /rom/lib/res2h.1", r"\d+\t/rom/lib/res2h.1\n")
    says(computer, "which ls", "/rom/bin/ls\n")
    computer.write_file("/tmp/file", b"text")
    says(computer, "ls -l file", r"-rw-r--r-- +1 user +\w+ +4 \w{3} \d\d \d\d:\d\d file\n")
    log = len(computer.log)
    says(computer, "logger -t tools a message", "")
    computer.wait_log("a message", soon(), log)


@only_emulator
@not_threads
def test_kill(computer):
    def start():
        program = computer.start_program("/rom/bin/sleep", "100", env=VARIABLES, folder="/tmp", pipes=("output",))
        return program, program.number

    for option in ("", "-s TERM", "-TERM", "-15", "-9", "-KILL"):
        program, number = start()
        says(computer, f"env kill {option} {number}", "")
        check(program.wait(soon()).how == "stopped", option)
    program, number = start()
    says(computer, f"env kill -0 {number}", "")
    says(computer, f"renice -n 3 {number}", "")
    says(computer, f"env kill -s 0 {number} 99999", "", 1, rb"kill: .*\n")
    program.end()


def test_smoke(computer):
    """A few, on the board too: what the table can't say is whether the files of its image are good."""
    output, result, _ = run_here(computer, "ls /rom/bin")
    names = output.decode().split("\n")
    check(result == 0 and {"[", "cat", "ls", "sh", "yes"} <= set(names), output)
    says(computer, "printf 'b\\na\\n' | sort | sed s/a/x/", "x\nb\n")
    says(computer, "grep -c '^[A-Z].*rom' /rom/readme.txt; wc -c <letters", r"\d+\n", 1, rb".*letters.*\n")
    says(computer, "wc /rom/readme.txt", r" *\d+ +\d+ +\d+ /rom/readme.txt\n")
    says(computer, "echo '2^70; l(1)' | bc -l", "1180591620717411303424\n0\n")
    says(computer, "mkdir -p one/two; printf 'b\\na\\n' >letters; cp letters one/two; cp -r one three; find three -type f -exec cat {} ';'", "b\na\n")
    says(computer, "tar -cf one.tar one; rm -r one three; tar -tf one.tar; echo one.tar | xargs rm", "one\none/two\none/two/letters\n")
    says(computer, "gzip letters; gunzip <letters.gz; tar -czf one.tgz letters.gz; rm letters.gz; tar -xzf one.tgz; gunzip letters.gz; cat letters", "b\\na\\nb\\na\\n")
    computer.write_file("/tmp/made", b"b\na\n")
    says(computer, "printf '%%!sort\\n%%p\\n' | vi -s -e made", "R0002 <made\na\nb\n")
    says(computer, "ls none", "", 1, rb"ls: .*none: No such file or directory\n")
    says(computer, "[ a = a ]", "")
    says(computer, "[ a = b ]", "", 1)
    says(computer, "[ a = a", "", 2, rb"\[: no matching \]\n")
    says(computer, "ps", r"(?s) +PID .*\n +1 +0 running .* pc-link\n.* sh\n.* ps\n")
    says(computer, "file /rom/bin/ps /rom/lib/core.1", r"\S+ a program for this computer\n\S+ a library for this computer\n")
