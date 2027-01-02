"""The mouse: its events reach the program that reads them."""
from pc_link import Ended
from pc_link.user_test import check, on_board, program_file, soon


@on_board
def test_events(computer):
    computer.write_file("/tmp/read-events.prog", program_file("read-events"))
    program = computer.start_program("/tmp/read-events.prog", "/dev/mouse/events", pipes=("output",))
    program.wait_output("ready\n", soon())
    computer.move_mouse(412, 230)
    computer.click()
    computer.wheel(2)
    computer.wheel(-1)
    lines = program.wait_output("w-\n", soon()).splitlines()
    check(lines == ["@412 230", "l+", "l-", "w+", "w+", "w-"], f"all, in order: {lines}")
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("finished", 0), f'"stop" ends it: {end}')
