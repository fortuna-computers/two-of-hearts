"""The shell's ps and kill, on both."""
import time

from pc_link import WRITE, Ended
from pc_link.user_test import check, on_board, program_file, soon

SHELL = "/rom/bin/shell"
CHILD = "/tmp/child"


def put_child(computer):
    computer.write_file(CHILD, program_file("shell-child"))


def start_child(computer, what, said):
    program = computer.start_program(CHILD, what, pipes=("output",))
    program.wait_output(said, soon())
    return program


def start_shell(computer, line):
    return computer.start_program(SHELL, "-c", line, folder="/tmp", pipes=("output", "error"))


def finish(program, seconds=None):
    """Its output, its error and its end."""
    found = []
    for stream in (program.output, program.error):
        data = b""
        while (piece := stream.read(seconds=seconds or soon())) is not None:
            data += piece
        found.append(data.decode())
    return (*found, program.wait(seconds or soon()))


def run(computer, line, output, error="", result=0):
    found = finish(start_shell(computer, line))
    ok = (output is None or found[0] == output) and found[1:] == (error, Ended("finished", result))
    check(ok, f"{line!r}: {found}, not {(output, error, result)}")
    return found[0]


def row(text, number):
    return next((line.split() for line in text.splitlines() if line.split()[:1] == [str(number)]), None)


@on_board
def test_list(computer):
    put_child(computer)
    waits, paused = start_child(computer, "wait", "waiting\n"), start_child(computer, "wait", "waiting\n")
    with computer.open_database(f"/proc/{paused.number}", WRITE) as folder:
        folder["pause"] = {}
    text = run(computer, "ps", None)
    lines = text.splitlines()
    check(lines[0].split() == ["number", "parent", "state", "memory", "time", "name"], text)
    own = computer.own_number()
    check(row(text, own)[1:] == ["0", "running", "-", "-", "pc-link"], f"{text}")
    check(row(text, waits.number)[1:3] == [str(own), "running"] and row(text, waits.number)[4] == "KB", text)
    check(row(text, paused.number)[2] == "paused" and row(text, paused.number)[-1] == "child", text)
    paused.end()
    text = run(computer, f"ps {waits.number}", None)
    for wanted in (f"number     {waits.number}\n", "name       child\n", f"path       {CHILD}\n",
                   f"parent     {own}\n", "state      running\n", "memory     ", "time       ", "library    /rom/lib/",
                   "thread 1 ", "waiting, "):
        check(wanted in text, f"{wanted!r} in {text}")
    text = run(computer, f"ps {own}", None)
    check("name       pc-link\n" in text and "thread" not in text and "memory     -\n" in text, text)
    for word in ("999999", "x", "0"):
        run(computer, f"ps {word}", "", f"ps: {word}: no such program\nresult 1\n", 1)
    run(computer, "ps 1 2", "", "usage: ps [NUMBER]\nresult 2\n", 2)
    waits.end()


@on_board
def test_list_while_they_end(computer):
    put_child(computer)
    for _ in range(3):
        program = computer.start_program(
            SHELL, folder="/tmp", pipes=("input", "output", "error"))
        program.input.write(b"./child result 0 &\n" * 5 + b"ps\n")
        program.input.close()
        output, error, end = finish(program)
        check(end == Ended("finished", 0) and "pc-link" in output and "no such" not in error, f"{output}{error}{end}")


@on_board
def test_kill(computer):
    put_child(computer)
    ends = start_child(computer, "wait", "waiting\n")
    answers = start_child(computer, "ignore", "ignoring\n")
    run(computer, f"kill {ends.number} {answers.number}", "")
    check(ends.wait(soon()).how == "stopped", "it was stopped")
    check(answers.wait(soon()) == Ended("finished", 5), "it ended by itself")

    deaf = start_child(computer, "deaf", "deaf\n")
    start = time.monotonic()
    run(computer, f"kill {deaf.number}", "", f"kill: {deaf.number} didn't end, so it was ended by force\n")
    check(time.monotonic() - start >= 2, "after 2 s")
    check(deaf.wait(soon()).how == "stopped", "by force")

    left = start_child(computer, "wait", "waiting\n")
    own = computer.own_number()
    run(computer, f"kill 999999 x {left.number}", "",
        "kill: 999999: no such program\nkill: x: no such program\nresult 1\n", 1)
    check(left.wait(soon()).how == "stopped", "the ones after a mistake are stopped too")
    run(computer, f"kill {own}", "", f"kill: {own}: not supported\nresult 1\n", 1)
    run(computer, "kill", "", "usage: kill NUMBER...\nresult 2\n", 2)


@on_board
def test_kill_itself_and_parent(computer):
    """Numbers go up by one: after the program `before` come the shell and then what it starts."""
    put_child(computer)
    before = computer.start_program(CHILD, "result", "0")
    before.wait(soon())
    own_kill = before.number + 2
    program = start_shell(computer, f"kill {own_kill}")
    check(program.number == before.number + 1, f"{program}, after {before}")
    found = finish(program)
    check(found == ("", "stopped\n", Ended("finished", 1)), f"itself: {found}")

    before = computer.start_program(CHILD, "result", "0")
    before.wait(soon())
    program = start_shell(computer, f"kill {before.number + 1}")
    found = finish(program)
    check(found == ("", "", Ended("finished", 0)), f"its parent: {found}")
