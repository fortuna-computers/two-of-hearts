"""Programs: input, output, and stopping them."""
from pc_link import Ended, TimeLimit
from pc_link.user_test import check, not_threads, program_file, soon

A_WHILE_S = 0.2  # to see that nothing happens


def start(computer, name, *arguments, **options):
    path = f"/tmp/{name}.prog"
    computer.write_file(path, program_file(name))
    return computer.start_program(path, *arguments, **options)


def check_goes_on(program, when):
    try:
        end = program.wait(A_WHILE_S)
    except TimeLimit:
        return
    check(False, f"{when} it goes on, but: {end}")


def check_answers(computer):
    """A program that starts at once, and works."""
    program = start(computer, "echo-input", pipes=("input", "output"))
    program.input.write(b"hello\n")
    program.wait_output("hello\n", soon())


def test_input_and_output(computer):
    program = start(computer, "echo-input", pipes=("input", "output"))
    for line in ("the first\n", "the second\n"):
        program.input.write(line.encode())
        answer = program.wait_output(line, soon())
        check(answer == line, f"only this line: {answer!r}")
    program.input.close()
    rest = program.output.read(seconds=soon())
    check(rest is None, f"its output ends too: {rest}")
    end = program.wait(soon())
    check(end == Ended("finished", 3), f"the end of the input ends it: {end}")


def test_ignores_stop(computer):
    """It has opened its signals, so "stop" is only a message, which it never reads."""
    program = start(computer, "signals", "i", "0")
    computer.wait_log(f"ready {program.number}", soon())
    program.ask_to_stop()
    check_goes_on(program, 'after "stop"')
    program.end()
    end = program.wait(soon())
    check(end == Ended("stopped", None), f"by force: {end}")
    check_answers(computer)


@not_threads  # it delays signals, so that a stuck program would never end
def test_stuck(computer):
    program = start(computer, "stuck")
    check_goes_on(program, "in its loop")
    check_answers(computer)
    program.end()
    end = program.wait(soon())
    check(end == Ended("stopped", None), f"by force: {end}")
    check_answers(computer)
