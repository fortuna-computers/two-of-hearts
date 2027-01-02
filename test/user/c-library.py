"""A program with the C library, which the system has in /rom/lib."""
from pc_link import Ended
from pc_link.user_test import check, on_board, program_file, soon


def start(computer, letter):
    path = "/tmp/c-ends.prog"
    computer.write_file(path, program_file("c-ends"))
    return computer.start_program(path, letter)


@on_board
def test_ends(computer):
    end = start(computer, "o").wait(soon())
    check(end == Ended("finished", 7), f"its result, after the functions of atexit: {end}")


@on_board
def test_crash(computer):
    """Inside the library: the log names the function and the library."""
    program = start(computer, "c")
    end = program.wait(soon())
    check(end.how == "crash", f"strlen(NULL) is a crash: {end}")
    line = computer.functions.name_place(computer.wait_log(f"({program.number}) crashed: ", soon()))
    check("in strlen, strlen.c:" in line and line.endswith(" of res2h.1"), f"where: {line}")


@on_board
def test_input_and_output(computer):
    """Each line is answered at once, and what has no end of line comes when the program ends."""
    path = "/tmp/c-answer.prog"
    computer.write_file(path, program_file("c-answer"))
    program = computer.start_program(path, pipes=("input", "output"))
    program.wait_output("ready\n", soon())
    for line in ("one", "two words", "é"):
        program.input.write(f"{line}\n".encode())
        text = program.wait_output("\n", soon())
        check(text == f"you wrote: {line}\n", f"its answer: {text!r}")
    program.input.write(b"\n")
    program.wait_output("bye", soon())
    end = program.wait(soon())
    check(end == Ended("finished", 0), f"c-answer ends well: {end}")


@on_board
def test_average(computer):
    """A program that reads numbers with scanf, and writes a decimal with printf."""
    path = "/tmp/c-average.prog"
    computer.write_file(path, program_file("c-average"))
    for numbers, result, text in (("1 2.5\n 4e0\n", 0, "3 numbers, average 2.50\n"), ("1 x", 1, "")):
        program = computer.start_program(path, pipes=("input", "output"))
        program.input.write(numbers.encode())
        program.input.close()
        if text:
            program.wait_output(text, soon())
        end = program.wait(soon())
        check(end == Ended("finished", result), f"c-average of {numbers!r}: {end}")
