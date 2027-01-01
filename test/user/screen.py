"""The screen: a program writes characters on the monitor, and they stay when it has ended."""
import struct

from pc_link import WRITE, Ended
from pc_link.user_test import check, program_file, soon

LINE = "Hello from a program"
WHITE, DARK_BLUE = 15, 4


def read_line(computer):
    """The beginning of the first row: its text, and the colors that it has."""
    with computer.open_block("/dev/screen/text") as text:
        cells = list(struct.iter_unpack("<HBB", text.read(0, 4 * len(LINE))))
    return "".join(chr(cell[0]) for cell in cells), {cell[1:] for cell in cells}


def check_line(computer, when):
    line, colors = read_line(computer)
    check(line == LINE and colors == {(WHITE, DARK_BLUE)}, f"{when} the line is there: {line!r}, {colors}")
    shows = computer.value("screen.text_mode").text
    check(shows == "yes", f"{when} the text shows: {shows}")


def empty_line(computer):
    with computer.open_block("/dev/screen/text", WRITE) as text:
        text.write(0, struct.pack("<HBB", ord(" "), 7, 0) * len(LINE))


def test_text_of_a_program(computer):
    computer.write_file("/tmp/write-text.prog", program_file("write-text"))
    program = computer.start_program("/tmp/write-text.prog", LINE, pipes=("output",))
    try:
        program.wait_output("ready\n", soon())
        check_line(computer, "while it runs")
        with computer.open_database("/dev/screen/settings") as settings:
            column = settings["text_cursor_column"]
        check(column == len(LINE), f"the cursor is after it: {column}")
        program.ask_to_stop()
        end = program.wait(soon())
        check(end == Ended("finished", 0), f'"stop" ends it: {end}')
        check_line(computer, "after its end")
    finally:
        computer.change("screen.text_mode", "no")
        empty_line(computer)
