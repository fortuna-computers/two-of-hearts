"""The keyboard: what is typed reaches the program that reads it."""
from pc_link import Ended
from pc_link.user_test import check, on_board, program_file, soon

TYPED = ["A+ a", "A- a", "LS+s", "B+s B", "B-s B", "LS-", "SP+  ", "SP-  ", "É+ é", "É- é"]
PRESSED = ["LC+c", "C+c", "C-c", "LC-"]


@on_board
def test_typing(computer):
    computer.write_file("/tmp/read-events.prog", program_file("read-events"))
    program = computer.start_program("/tmp/read-events.prog", "/dev/keyboard/events", pipes=("output",))
    program.wait_output("ready\n", soon())
    computer.type("aB é")
    computer.press("c+C")
    lines = program.wait_output("LC-\n", soon()).splitlines()
    check(lines == TYPED + PRESSED, f"all, in order: {lines}")
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("finished", 0), f'"stop" ends it: {end}')
