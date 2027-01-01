"""A program with the C library, which the system has in /rom/lib."""
from pc_link import Ended
from pc_link.user_test import check, program_file, soon


def start(computer, letter):
    path = "/tmp/c-ends.prog"
    computer.write_file(path, program_file("c-ends"))
    return computer.start_program(path, letter)


def test_ends(computer):
    end = start(computer, "o").wait(soon())
    check(end == Ended("finished", 7), f"its result, after the functions of atexit: {end}")


def test_crash(computer):
    """Inside the library: the log names the function and the library."""
    program = start(computer, "c")
    end = program.wait(soon())
    check(end.how == "crash", f"strlen(NULL) is a crash: {end}")
    line = computer.functions.name_place(computer.wait_log(f"({program.number}) crashed: ", soon()))
    check("in strlen, strlen.c:" in line and line.endswith(" of res2h.1"), f"where: {line}")
