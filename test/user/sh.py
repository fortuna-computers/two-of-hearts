"""The program sh, on both: with -c, with a script, lines from its input, and typed in the program terminal. How a line is
read: test/pc/sh-parts.c. All that it does in a terminal: test/kernel/sh-typing.c.
system, popen and scripts that a program starts, compared with Linux: test/programs/posix-system.c."""
import importlib.util
import time
from pathlib import Path

from pc_link import WRITE, Refused
from pc_link.user_test import check, on_board, program_file, soon


def load(name):
    """Another file of tests, for what it has."""
    spec = importlib.util.spec_from_file_location(f"{name}_tests", Path(__file__).with_name(f"{name}.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


shell, terminal = load("shell"), load("terminal")

SH, BIN_SH = "/rom/bin/sh", "/bin/sh"  # the second is what system() starts
CHILD = "/tmp/bin/child"  # its words: test/programs/posix-children.h and posix-programs.c
PATH = {"PATH": "/tmp/bin:/rom/bin"}


def put(computer, path, data, executable=True):
    computer.write_file(path, data)
    folder, _, name = path.rpartition("/")
    with computer.open_database(folder, WRITE) as names:
        names[f"{name}/executable"] = executable


def put_programs(computer):
    computer.make_folder("/tmp/bin")
    put(computer, CHILD, program_file("posix-programs"))


def start(computer, *arguments, **options):
    return computer.start_program(SH, *arguments, **{"folder": "/tmp", "pipes": ("output", "error"), "env": PATH, **options})


def check_program(program, output, error="", result=0):
    shell.check_program(program, output, error, result)


def run(computer, line, output, error="", result=0, **options):
    check_program(start(computer, "-c", line, **options), output, error, result)


def run_lines(computer, lines, output, error="", result=0, **options):
    """From its input."""
    program = start(computer, pipes=("input", "output", "error"), **options)
    program.input.write(lines.encode())
    program.input.close()
    check_program(program, output, error, result)


def list_running(computer, path=CHILD):
    found = []
    with computer.open_database("/proc") as programs:
        numbers = [name for name in programs.keys() if name.isdigit()]
    for number in numbers:
        try:
            with computer.open_database(f"/proc/{number}/info") as info:
                if info["path"] == path:
                    found.append(int(number))
        except Refused:  # it has just ended
            pass
    return found


def wait_running(computer, count, path=CHILD):
    limit = time.monotonic() + soon()
    while len(found := list_running(computer, path)) != count:
        check(time.monotonic() < limit, f"of {path} run {found}, not {count}")
        time.sleep(0.02)
    return found


@on_board
def test_syntax(computer):
    put_programs(computer)
    for line, output in (
            ("echo a \"b c\" 'd  e' f\\ g", "a b c d  e f g\n"), ("echo \"$WORD\" '$WORD'", "own $WORD\n"),
            ("echo a; echo b", "a\nb\n"), ("X=\"a  b\"; echo $X; child say $X", "a  b\n/"), ("echo $NONE a", "a\n"),
            ("WORD=new; child say", "WORD=new open\n"), ("echo ${WORD}s $? # text", "owns 0\n"),
            ("echo a\necho b\n\n", "a\nb\n"), ("cd /rom/lib; pwd", "/rom/lib\n"), ("cd bin; pwd", "/tmp/bin\n"), ("cd /rom/bin; ./echo a", "a\n"),
            ("unset WORD; echo x$WORD", "x\n"), ("alias e='echo a'; e b", "e: "), ("echo *", "*\n"),
            ("child exit 7; echo $?", "7\n"), ("", ""), ("$NONE", "")):
        program = start(computer, "-c", line, env={**PATH, "WORD": "own"})
        found = shell.read_all(program.output), shell.read_all(program.error), program.wait(soon())
        if line.startswith("X="):  # the variable with two spaces is one argument
            check(found[0].startswith("a  b\n") and "say a  b in /tmp" in found[0], f"{line}: {found}")
        elif "child say" in line:
            check(found[0].endswith(output), f"{line}: {found}")
        elif line.startswith("alias"):  # an alias counts from the next line on
            check(found[2].result == 127 and found[1] == "sh: e: command not found\n", f"{line}: {found}")
        else:
            check((found[0], found[1], found[2].result) == (output, "", 0), f"{line}: {found}")
    run(computer, "alias e='echo a'\ne b", "a b\n")
    check_program(start(computer, "-c", "echo $0 $# $2 \"$@\"; shift; echo $1", "name", "a", "b c"),
                  "name 2 b c a b c\nb c\n")
    run(computer, "exit 300", "", "", 44)
    run(computer, "child exit 5", "", "", 5)


@on_board
def test_errors(computer):
    put_programs(computer)
    for line, error, result in (
            ("echo 'a", "unterminated '", 2), ("| a", "syntax error near |", 2), ("echo a &&  b", "&& is not supported yet", 2),
            ("a || b", "|| is not supported yet", 2), ("echo 3>f", "3>: only 0, 1 and 2 can be redirected", 2),
            ("A=b echo", "NAME=value before a command is not supported yet; set it on its own first", 2),
            ("cd | echo", "built-ins (cd, alias, jobs...) can't be piped, redirected or run with &", 2),
            ("none", "none: command not found", 127), ("./none", "./none: no such file", 127),
            ("kshell", "kshell: command not found", 127), ("echo >/tmp/bin", "/tmp/bin: Is a directory", 1),
            ("cat <none", "none: No such file or directory", 1)):
        run(computer, line, "", f"sh: {error}\n", result)
    usage = "usage: sh [-c COMMAND [NAME [ARG...]] | FILE [ARG...]]\n"
    check_program(start(computer, "-x"), "", usage, 2)
    check_program(start(computer, "-c"), "", "sh: -c: a command is needed\n", 2)
    short = {"PATH": "/rom/bin"}  # what the PC link starts has little room beside such a line
    run(computer, "echo " + "a" * 4091, "", "sh: -c: line too long (at most 4094 characters)\n", 2, env=short)
    run(computer, "echo " + "a" * 4089, "a" * 4089 + "\n", env=short)
    run_lines(computer, "echo " + "a" * 9000 + "\necho b\n", "b\n", "sh: line too long (at most 4094 characters)\n")
    # Not in the current folder, only in PATH.
    run(computer, "echo a", "", "sh: echo: command not found\n", 127, folder="/rom/bin", env={"PATH": "/none:/rom/lib"})


@on_board
def test_pipes(computer):
    put_programs(computer)
    run(computer, "echo a | cat | cat", "a\n")
    run(computer, "child exit 3 | child exit 4", "", "", 4)
    run(computer, "child exit 4 | echo b", "b\n")
    run(computer, "none | echo b", "b\n", "sh: none: command not found\n")
    data = bytes(range(256)) * 4096
    computer.write_file("/tmp/data", data)
    run(computer, "cat <data | cat | cat >copied", "")
    check(computer.read_file("/tmp/copied") == data, "all of it came through")
    # It writes for ever, and who reads ends first: nobody else may hold the end that reads.
    run(computer, "child write 2000000000 | child first 5 >f", "")
    wait_running(computer, 0)
    # A child has only 0, 1 and 2.
    for line in ("child say | cat", "echo | child say", "child say 2>&1 >f; cat <f", "child say <f 2>f"):
        program = start(computer, "-c", line)
        text = shell.read_all(program.output)
        check(text.endswith("WORD= open\n"), f"{line}: {text!r}")


@on_board
def test_files(computer):
    put_programs(computer)

    def file(name):
        return computer.read_file(f"/tmp/{name}").decode()

    run(computer, "child both >f 2>&1", "")
    check(file("f") == "outerr", file("f"))
    run(computer, "child both 2>&1 >f", "err")
    check(file("f") == "out", file("f"))
    run(computer, "child both 2>e >o; child both >>o 2>>e; cat <o", "outout")
    check(file("e") == "errerr", file("e"))
    run(computer, "echo a >&2", "", "a\n")
    run(computer, "child both 2>&1 | cat", "outerr")
    run(computer, "$NONE >o", "", "sh: empty command (its words expanded to nothing)\n", 2)
    check(file("o") == "outout", "the file wasn't emptied")


@on_board
def test_scripts(computer):
    put_programs(computer)
    put(computer, "/tmp/s", b"#!/bin/sh\necho $0 $# \"$2\"\nA=b\necho $A\nexit 3\necho never\n")
    check_program(start(computer, "s", "a", "b c"), "s 2 b c\nb\n", "", 3)
    check_program(start(computer, "/tmp/s"), "/tmp/s 0 \nb\n", "", 3)
    run(computer, "./s a 'b  c'", "./s 2 b  c\nb\n", "", 3)
    put(computer, "/tmp/bin/t", b"#!/bin/sh\necho $0\n")
    run(computer, "t", "/tmp/bin/t\n")
    check_program(start(computer, "t"), "t\n")
    computer.write_file("/tmp/wrong", b"echo a\necho 'b\n\nnone\nchild exit 9")
    check_program(start(computer, "wrong"), "a\n", "sh: wrong:2: unterminated '\nsh: none: command not found\n", 9)
    check_program(start(computer, "none"), "", "sh: none: no such file\n", 127)
    check_program(start(computer, "/tmp/bin"), "", "sh: /tmp/bin: Is a directory\n", 126)
    check_program(start(computer, "bin/child"), "", "sh: bin/child: not a script\n", 126)
    computer.write_file("/tmp/empty", b"")
    check_program(start(computer, "empty"), "")
    # A program reads the input of sh, not its script.
    computer.write_file("/tmp/reads", b"cat\necho end\n")
    program = start(computer, "reads", pipes=("input", "output", "error"))
    program.input.write(b"typed\n")
    program.input.close()
    check_program(program, "typed\nend\n")


@on_board
def test_input(computer):
    """A program reads what comes after its own line."""
    put_programs(computer)
    run_lines(computer, "echo a\nchild first 6\nfirst\necho b\nchild exit 6", "a\nfirst\nb\n", "", 6)
    run_lines(computer, "cat\nrest\nof it", "rest\nof it")
    run_lines(computer, "exit 7\necho never\n", "", "", 7)
    run_lines(computer, "", "")


@on_board
def test_ends(computer):
    """What it says and gives when a program doesn't end by itself, or can't start."""
    put_programs(computer)
    run(computer, "child crash", "", "Segmentation fault\n", 139)
    program = start(computer, "-c", "child wait")
    program.wait_output("w", soon())
    [number] = wait_running(computer, 1)
    with computer.open_stream(f"/proc/{number}/signals", WRITE) as signals:
        signals.write(b"stop")
    check_program(program, "", "Terminated\n", 143)
    file = program_file("posix-programs")
    other = bytearray(file)
    other[18] ^= 0xff  # the processor, in the header of ELF
    put(computer, "/tmp/other", bytes(other))
    run(computer, "./other", "", "sh: ./other: not a program\n", 126)
    put(computer, "/tmp/text", b"just text\n")
    run(computer, "./text", "", "sh: ./text: not a program\n", 126)
    put(computer, "/tmp/unmarked", file, executable=False)
    run(computer, "./unmarked", "", "sh: ./unmarked: permission denied (chmod +x ./unmarked?)\n", 126)
    missing = "a library or interpreter that it needs is missing (the log names it)"
    check(b"posix.1\0" in file, "it names its library")
    put(computer, "/tmp/needs", file.replace(b"posix.1\0", b"nosix.1\0"))
    run(computer, "./needs", "", f"sh: ./needs: {missing}\n", 127)
    computer.wait_log("no library nosix.1", soon())
    for line, name in (("#!/rom/none", "/rom/none"), ("#!/usr/bin/env none", "none")):
        put(computer, "/tmp/script", f"{line}\n".encode())
        run(computer, "./script", "", f"sh: ./script: {missing}\n", 127)
        computer.wait_log(f"cannot start ./script: no program {name},", soon())


@on_board
def test_ended_by_force(computer):
    """Only who ends a program by force knows that it was SIGKILL, so for sh it was stopped."""
    put_programs(computer)
    program = start(computer, "-c", "child wait")
    program.wait_output("w", soon())
    computer.remove(f"/proc/{wait_running(computer, 1)[0]}")
    check_program(program, "", "Terminated\n", 143)


@on_board
def test_background(computer):
    put_programs(computer)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(b"cat >f &\n")  # its input ends at once, and isn't that of sh
    number = program.wait_output("]\n", soon()).strip()
    # Before which line sh hears of the end is a matter of moments, so it gets lines until it says so.
    limit = time.monotonic() + soon()
    said = ""
    while f"{number} done  cat\n" not in said:
        check(time.monotonic() < limit, f"it said {said!r}, and not that {number} is done")
        program.input.write(b"echo on\n")
        said += program.wait_output("on\n", soon())
    program.input.write(b"child wait &\n")
    program.wait_output("w", soon())
    program.input.write(b"exit 2\n")
    end = program.wait(soon())  # its output goes on with the one that is left
    check(end.result == 2, f"its end: {end}")
    [left] = wait_running(computer, 1)
    computer.remove(f"/proc/{left}")
    wait_running(computer, 0)


@on_board
def test_ctrl_c(computer):
    """In system(): the program, its sh and what that runs, all end."""
    put_programs(computer)
    asks = "/tmp/asks"
    computer.write_file(asks, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        line = f"{asks} s '{CHILD} wait'"
        t.type(f"{line}\r")
        wait_running(computer, 1)
        t.wait_screen(shell.HELP, shell.PROMPT + line, "w")
        check(len(list_running(computer, asks)) == 1 and len(list_running(computer, BIN_SH)) == 1, "all three run")
        t.type("\x03")
        t.wait_line("")
        for path in (CHILD, BIN_SH, asks):
            wait_running(computer, 0, path)


def stack_used(computer, number):
    with computer.open_database(f"/proc/{number}/threads") as threads:
        each = [name for name in threads.keys() if name.isdigit()]
    used = []
    for thread in each:
        with computer.open_database(f"/proc/{number}/threads/{thread}/info") as info:
            used.append(info["stack_used"])
    return max(used)


@on_board
def test_stack(computer):
    """With the longest pipeline of the most words, it leaves most of its 64 KB."""
    put_programs(computer)
    words = " ".join(["a"] * 255)
    program = start(computer, pipes=("input", "output", "error"))
    program.input.write(f"echo {words}{' | cat' * 7}\n".encode())
    program.wait_output(f"{words}\n", soon())
    used = stack_used(computer, program.number)
    program.input.close()
    check_program(program, "")
    check(used < 32 * 1024, f"it used {used} bytes")


@on_board
def test_terminal(computer):
    """On the monitor and with the keyboard: a command, Tab, an arrow, `exit`. Tab and the editor leave most of the stack."""
    put_programs(computer)
    with terminal.terminal_with(computer, SH, folder="/tmp", env=PATH) as program:
        terminal.wait_screen(computer, "/tmp$", (6, 0))
        computer.type("ech")
        computer.press("TB")
        computer.type("ab\n")
        terminal.wait_screen(computer, "/tmp$ echo ab\nab\n/tmp$", (6, 2))
        computer.press("UP")
        terminal.wait_screen(computer, "/tmp$ echo ab\nab\n/tmp$ echo ab", (13, 2))
        computer.press("BS")
        computer.type("c\n")
        terminal.wait_screen(computer, "/tmp$ echo ab\nab\n/tmp$ echo ac\nac\n/tmp$", (6, 4))
        [number] = list_running(computer, SH)
        used = stack_used(computer, number)
        check(used < 40 * 1024, f"it used {used} bytes")  # on the PC 20 KB more than on the board
        computer.type("exit 3\n")
        terminal.check_end(program, 3)
