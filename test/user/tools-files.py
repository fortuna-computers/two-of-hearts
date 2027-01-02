"""cp, mv, find, xargs and tar of /rom/bin, compared with Linux as in tools.py. Here so that the two run at the same time,
each in its emulator. None of them on the board, where test_smoke of tools.py has one line of each."""
import importlib.util
import os
import subprocess
import tempfile
from pathlib import Path

from pc_link.user_test import check, not_threads, only_emulator

spec = importlib.util.spec_from_file_location("tools_tests", Path(__file__).with_name("tools.py"))
tools = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tools)
compare, says = tools.compare, tools.says

TREE = ("mkdir -p t/a/b t/c; echo one >t/one; echo two >t/a/two; echo three >t/a/b/three; ln -s ../one t/c/link; "
        "ln -s none t/broken; touch -d 2001-02-03T04:05:06 t/one; chmod +x t/a/two")
DATE = "| tr -s ' ' | cut -d ' ' -f 1,6-"


@only_emulator
@not_threads
def test_copies(computer):
    compare(
        computer, TREE,
        "cp letters new; cmp letters new", "cp letters words; cmp letters words", "cp letters table t; ls t; cmp table t/table", "cp letters none/x", "cp none x", "cp letters", "cp", "cp -x a b",
        "cp letters left none; ls none", "cp letters table new", "cp letters letters", "cp letters .", "cp t x", "cp -v letters new", "cp empty new; wc -c new", "cp bytes new; cmp bytes new",
        "cp -r t u; find u | sort; cat u/a/b/three; readlink u/broken u/c/link", "cp -r t u; find u | sort", "cp -R t v; ls -R v", "cp -r t/ w; ls w", "cp -rv t/a y | sort",
        "ls -l u/a/two | cut -c 1-10", "cp t/a/two two; ls -l two | cut -c 1-10", "cp -p t/one one; ls -l one " + DATE, "cp -a t z; ls -l z/one z/c/link | cut -c 1", "ls -l z/one " + DATE,
        "cp -P t/c/link link; readlink link", "rm link; cp -L t/c/link link; cat link; readlink link", "cp t/c/link link; cat link", "cp t/broken x", "cp -P t/broken x; readlink x", "cp -P t/broken x",
        "cp -fP t/c/link x; readlink x", "cp -rL t/c followed; cat followed/link", "cp -rH t/c link2; readlink link2/link", "cp -f letters new; cmp letters new",
        "chmod -w new; cp -f table new; cat new", "cp t/one/x new", "cp -r t t/one", "mkdir t/inside; cp -r t t/inside; find t/inside | sort; rm -r t/inside", "cp -rL t/a t/a/b; find t/a/b | sort; rm -r t/a/b/a", "cp -r t none/x", "cp -i letters new <empty; cat new", "echo y | cp -i letters new; cat new", "echo n | cp -i left new; cat new",
        "mkdir pipe; cp -r pipe/. t; ls t", "cp letters 'a b'; cat 'a b'", "cp accents é; cat é",
        "mv new moved; cat moved; ls new", "mv moved t; ls t", "mv letters table t; ls letters table t", "mv none x", "mv", "mv letters", "mv -x a b", "mv left right none", "mv left right words", "mv left right; cat right",
        "mv t/a t/d; find t | sort", "mv u t; ls t", "mv t/c/link .; readlink link", "mv words words", "mv v w; ls w", "mv w w/inside", "mv -f numbers moved; cat moved", "mv z/a z/one", "mv t/one z/c; ls z/c", "mv moved z/")


@only_emulator
@not_threads
def test_find(computer):
    compare(
        computer, TREE,
        "find t | sort", "find t/one", "find t/ | sort", "find t letters | sort", "find none", "find", "find t -x", "find t none | sort", "find -x t", "find t -name", "find t x -name a", "find . -name one",
        "find t -name 't*' | sort", "find t -name one -print", "find t -name '[ab]' | sort", "find t -path 't/a/*' | sort", "find t -type f | sort", "find t -type d | sort", "find t -type l | sort", "find t -type x",
        "find -L t -type f | sort", "find -H t/c/link -type f", "find t/c/link -type f", "find -L t -type l", "find t -newer t/one -type f | sort", "find t/one -newer letters", "find t -newer none",
        "find t -size 4c | sort", "find t -size -5c -type f | sort", "find t -size +4c -type f | sort", "find t -size 1 -type f | sort", "find long bytes -size +200c", "find t -size x",
        "find t -mtime +1000 -type f", "find t -mtime -1 -type f | sort", "find t -atime +0 -name two", "find t -perm 755 -type f", "find t -perm -100 -type f", "find t -perm 644 -type f | sort",
        "find t ! -type d | sort", "find t ! -name one -type f | sort", "find t -name one -o -name two | sort", "find t '(' -name one -o -name two ')' -type f -print | sort", "find t -name one -a -type f", "find t '('", "find t/one ')'", "find t '(' ')'", "find t !", "find t -o",
        "find t -name a -prune -o -print | sort", "find t -name b -prune", "find t/a/b -depth", "find t/a/b", "find t -xdev -name two", "find t/a/b -print0 | od -c | tail -n 1", "find t/a/b -print0 | od -t c", "find t -user none", "find t -nouser", "find t -links x",
        "find t/one -exec echo found {} ';'", "find t -type f -exec cat {} ';' | sort", "find t/one -exec echo {} {} ';'", "find t -type f -exec false ';' -print", "find t -type f -exec grep -q three {} ';' -print",
        "find t/one -exec none {} ';'", "find t/one -exec ./letters {} ';'", "find t/one -exec none {} ';' -print", "find t/one -exec none {} +", "find t/one letters -exec echo a b {} +", "find t -type f -exec cat {} + | sort", "find t/one -exec false {} +",
        "find t/one -exec echo {}", "find t/one -exec /bin/sh -c 'echo $0; exit 3' {} ';'", "find t/one -print -exec echo then ';'", "find t -name nothing -exec echo {} +", "echo y | find t/one -ok echo {} ';'", "echo n | find t/one -ok echo {} ';'",
        "find t/a -type f -exec rm {} ';'; find t | sort", "find 'a b' accents -name 'a*'", "find t -type d -exec ls -d {} + | sort")


@only_emulator
@not_threads
def test_xargs(computer):
    compare(
        computer,
        "xargs echo <words", "xargs <words", "xargs -n 2 echo <words", "xargs -n 1 <letters", "echo a b | xargs -n 5 echo x", "xargs -I @ echo 'a @ b @' <words", "printf 'one two\\nthree\\n' | xargs -I {} echo '<{}>'",
        "printf 'a b\\0c\\0' | xargs -0 -n 1 echo", "printf 'a\\nb\\0' | xargs -0 echo", "printf '\"a b\" c\\n' | xargs -n 1 echo", "printf \"'a  b' c\\n\" | xargs -n 1 echo", "printf 'a\\\\ b c\\n' | xargs -n 1 echo", "printf '\"a b' | xargs echo", "printf \"'a\" | xargs echo",
        "printf 'a\\\\' | xargs echo", "xargs echo <empty", "xargs <empty", "xargs -r echo <empty", "printf '\\n\\n' | xargs echo x", "printf 'a\\n\\nb\\n' | xargs echo",
        "echo a | xargs false", "echo a b | xargs -n 1 false", "echo a | xargs none", "echo a | xargs ./letters", "echo a | xargs /bin/sh -c 'exit 255'", "echo a | xargs /bin/sh -c 'exit 7'", "echo 'echo a | xargs yes; echo $? >code' >script; /bin/sh script | head -n 1; cat code", "echo a b | xargs -n 1 /bin/sh -c 'echo $0; exit 255'",
        "echo a b c | xargs -E b echo", "echo a b | xargs -t echo", "echo a b c d | xargs -s 15 echo", "echo abcdefghijklmnop | xargs -s 10 echo", "echo a b c | xargs -n 3 -x -s 10 echo", "xargs -n x echo <words", "xargs -q", "xargs -n 0 echo <words",
        "seq 3000 | xargs echo | wc -w", "seq 20 | xargs -n 3 echo", "seq 6 | xargs -n 1 -P 3 echo | sort", "echo é ação | xargs -n 1 echo", "ls | xargs wc -c", "echo letters | xargs cat", "echo a | xargs -n 1 echo b; echo c | xargs echo",
        "find . -name 'l*' -print0 | xargs -0 ls", "echo a | xargs env", "printf 'a\\tb\\n' | xargs -n 1 echo")


@only_emulator
@not_threads
def test_tar(computer):
    name = "n" * 60
    compare(
        computer, TREE, f"mkdir -p t/{name}/{name}; echo deep >t/{name}/{name}/file",
        "tar -cf a.tar t; tar -tf a.tar | sort", "mkdir x; tar -xf a.tar -C x; find x | sort; cat x/t/a/b/three", f"cat x/t/{name}/{name}/file; ls x/t/{name}/{name}", "ls -l x/t/one " + DATE, "ls -l x/t/a/two x/t/one | cut -c 1-10", "readlink x/t/c/link x/t/broken",
        "tar cf b.tar letters words; tar tf b.tar", "tar xf b.tar; cmp letters words", "tar -xvf b.tar letters", "tar -xf b.tar none", "tar -cvf b.tar t/a/b", "tar -cf - letters | tar -tf -", "tar -c letters | tar -t", "tar c letters bytes | tar x -C x; cmp bytes x/bytes",
        "tar -C t -cf c.tar one a; tar -tf c.tar | sort", "tar -xf a.tar t/a; ls t/a", "tar -xmf c.tar; cat one", "tar -chf d.tar t/c; mkdir y; tar -xf d.tar -C y; cat y/t/c/link; readlink y/t/c/link", "tar -cf e.tar empty; tar -tf e.tar", "tar -cf e.tar none; tar -tf e.tar",
        "tar -tf none", "tar -tf letters", "tar", "tar -q", "tar -cf", "tar -cf z.tar", "tar -xf a.tar -C none", "tar -cf b.tar letters words; dd if=b.tar bs=700 count=1 2>x/errors | tar -x -C y; cat y/letters", "tar -cf self.tar self.tar letters; tar -tf self.tar", "tar -tf empty",
        "tar -xf b.tar; tar -xf b.tar; ls t/a", "tar -cf é.tar accents é; tar -tf é.tar")
    # Each reads what the other wrote: here sbase's, there GNU's.
    computer.make_folder("/tmp/both")
    with tempfile.TemporaryDirectory() as folder:
        files = {"short": b"text\n", f"{name}/{name}": bytes(range(256)) * 10, "empty": b"", "ação": b"x" * 512}
        Path(folder, "there", name).mkdir(parents=True)
        for file, data in files.items():
            Path(folder, "there", file).write_bytes(data)
        os.symlink("short", Path(folder, "there", "link"))
        for form in ("gnu", "ustar", "pax"):
            there = subprocess.run(["tar", f"--format={form}", "-cf", "-", "there"], cwd=folder, capture_output=True, check=True).stdout
            computer.write_file("/tmp/both/there.tar", there)
            says(computer, "rm -rf there; tar -xf there.tar; readlink there/link", "short\n", folder="/tmp/both")
            for file in files:
                check(computer.read_file(f"/tmp/both/there/{file}") == Path(folder, "there", file).read_bytes(), f"{form}: {file}")
        says(computer, "mv there here; tar -cf here.tar here", "", folder="/tmp/both")
        Path(folder, "here.tar").write_bytes(computer.read_file("/tmp/both/here.tar"))
        subprocess.run(["tar", "-xf", "here.tar"], cwd=folder, check=True)
        for file in files:
            check(Path(folder, "here", file).read_bytes() == Path(folder, "there", file).read_bytes(), f"back: {file}")
        check(os.readlink(Path(folder, "here", "link")) == "short", "a link")


@only_emulator
@not_threads
def test_tar_filter(computer):
    """Any program is a filter for tar. The real gzip: tools-gzip.py."""
    computer.make_folder("/tmp/filter")
    for name, text in (("gzip", "#!/bin/sh\ntr a-z b-za\n"), ("compress", "#!/bin/sh\ncat\nexit 3\n")):
        computer.write_file(f"/tmp/filter/{name}", text.encode())
    computer.write_file("/tmp/work", b"abc\n")
    path = "/tmp/filter:/rom/bin"
    says(computer, "chmod +x filter/gzip filter/compress; tar -czf a.tgz work; head -n 1 a.tgz | cut -b 1-4", "xpsl\n", PATH=path)
    says(computer, "tar -cZf a.tar work", "", 1, rb"tar: compress failed\n", PATH=path)
    says(computer, "tar -tZf a.tar", "work\n", 1, rb"tar: compress failed\n", PATH=path)
    says(computer, "tar -tJf a.tar", "", 1, rb"tar: execlp xz: .*\ntar: xz failed\n", PATH=path)
    says(computer, "ls /proc | wc -l; tar -tZf a.tar >none 2>&1; ls /proc | wc -l", r"(\d+)\n\1\n", PATH=path)


DEEP = "d/" * 100


@only_emulator
@not_threads
def test_deep_folders(computer):
    """Each level takes stack and something open. The stack of 64 KB is only on the board: doc/user/tools.md."""
    compare(
        computer, f"mkdir -p {DEEP}; echo end >{DEEP}file", "cp -r d copy; find copy | wc", f"cat copy/{DEEP[2:]}file", "ls -R copy | cksum", "du -a copy | wc -l", "find copy -type f", "tar -cf deep.tar copy; tar -tf deep.tar | cksum",
        "chmod -R 755 copy", "mv copy moved; rm -r moved; ls -d moved", "rm -r d; ls -d d")


@only_emulator
@not_threads
def test_card(computer):
    """From a card to another: mv then copies, and removes."""
    made = "cd /tmp/work; mkdir -p t/a; echo one >t/one; echo two >t/a/two; touch -d 2001-02-03T04:05:06 t/one; "
    computer.make_folder("/tmp/work")
    says(computer, made + "cp -r t /sd/tools; find /sd/tools | sort; cat /sd/tools/a/two", "/sd/tools\n/sd/tools/a\n/sd/tools/a/two\n/sd/tools/one\ntwo\n")
    says(computer, "cp -r /sd/tools back; cat back/one back/a/two", "one\ntwo\n")
    says(computer, "mv /tmp/work/t /sd/tools/t; ls -d /tmp/work/t; ls -l /sd/tools/t/one", r"(?s).* Feb 03  2001 .*one\n", 0, rb"ls: .*\n")
    says(computer, "mv /sd/tools moved; cat moved/t/a/two; ls -d /sd/tools", "two\n", 1, rb"ls: .*\n")
    says(computer, "cp letters", "", 1, rb"usage: cp .*\n")
    says(computer, "cp -a /dev/null copy", "", 1, rb"cp: /dev/null is a device, a pipe or a socket, and can't be copied\n")
