"""The screen: a program writes characters on the monitor, or draws, and that stays when it has ended."""
import struct
import time

from pc_link import WRITE, Ended, Picture
from pc_link.user_test import check, check_picture, on_board, program_file, soon

LINE = "Hello from a program"
WHITE, DARK_BLUE = 15, 4
FONT_WIDTH, FONT_HEIGHT = 7, 14  # of utilities/font.h
BARS, FIRST_COLOR = 16, 240  # of draw-picture.c
PALETTE_BYTES = 512
MEASURE_S = 2
GAME = (320, 240)  # not every computer has it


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


def color_at(picture, x, y):
    return picture.colors[picture.pixels[y * picture.width + x]]


def check_text_screenshot(computer):
    """Of the line: its paper, the cursor after it and the border around the cells."""
    with computer.open_database("/dev/screen/settings") as settings:
        width, height = settings["width"], settings["height"]
        left = (width - settings["text_columns"] * FONT_WIDTH) // 2
        top = (height - settings["text_rows"] * FONT_HEIGHT) // 2
    picture = computer.screenshot()
    check((picture.width, picture.height) == (width, height), f"the size: {picture.width}x{picture.height}")
    check(len(picture.pixels) == width * height, f"the picture has {len(picture.pixels)} bytes")
    for what, x, expected in (("the border", 0, (0, 0, 0)), ("the paper", left, (0, 0, 0xaa)),
                              ("the cursor", left + len(LINE) * FONT_WIDTH, (0x55, 0xff, 0x55))):
        found = color_at(picture, x, top)  # the first line of the letters is empty
        check(found == expected, f"{what} has the color {found}, not {expected}")
    letters = {color_at(picture, left + x, top + y)
               for x in range(len(LINE) * FONT_WIDTH) for y in range(FONT_HEIGHT)}
    check(letters == {(0, 0, 0xaa), (0xff, 0xff, 0xff)}, f"white letters on dark blue: {sorted(letters)}")


@on_board
def test_text_of_a_program(computer):
    computer.write_file("/tmp/write-text.prog", program_file("write-text"))
    program = computer.start_program("/tmp/write-text.prog", LINE, pipes=("output",))
    try:
        program.wait_output("ready\n", soon())
        check_line(computer, "while it runs")
        with computer.open_database("/dev/screen/settings") as settings:
            column = settings["text_cursor_column"]
        check(column == len(LINE), f"the cursor is after it: {column}")
        check_text_screenshot(computer)
        program.ask_to_stop()
        end = program.wait(soon())
        check(end == Ended("finished", 0), f'"stop" ends it: {end}')
        check_line(computer, "after its end")
    finally:
        computer.change("screen.text_mode", "no")
        empty_line(computer)


def read_block(computer, name):
    with computer.open_block(f"/dev/screen/{name}") as block:
        return block.read(0, block.size())


def set_size(computer, width, height):
    with computer.open_database("/dev/screen/settings", WRITE) as settings:
        settings["width"] = width
        settings["height"] = height


def bars(width, height):
    """What draw-picture.c draws."""
    colors = [(0, 0, 0)] * FIRST_COLOR + [(i * 17, (15 - i) * 17, 8 * 17) for i in range(BARS)]
    line = bytes(FIRST_COLOR + x * BARS // width for x in range(width))
    return Picture(width, height, line * height, colors)


def check_bars(computer, width, height):
    check_picture(computer, bars(width, height))
    # The PC still reads the picture that a program draws in, here its first line, and the palette.
    with computer.open_block("/dev/screen/pixels0") as pixels:
        size, line = pixels.size(), pixels.read(0, width)
    check(size == width * height, f"the picture has {size} bytes")
    check(line == bars(width, 1).pixels, f"the bars are in the picture of {width}x{height}")
    colors = struct.unpack("<256H", read_block(computer, "palette"))[FIRST_COLOR:]
    check(colors == tuple(i << 8 | (15 - i) << 4 | 8 for i in range(BARS)), f"and their colors: {colors}")


def check_picture_screenshot(computer, width, height):
    picture = computer.screenshot()
    check((picture.width, picture.height) == (width, height), f"the size: {picture.width}x{picture.height}")
    for bar in (0, BARS // 2, BARS - 1):
        found = color_at(picture, bar * width // BARS + 1, height // 2)
        expected = (bar * 17, (15 - bar) * 17, 8 * 17)
        check(found == expected, f"bar {bar} has the color {found}, not {expected}")


def draw(computer, width, height):
    program = computer.start_program("/tmp/draw-picture.prog", pipes=("output",))
    program.wait_output("ready\n", soon())
    check_bars(computer, width, height)
    check_picture_screenshot(computer, width, height)
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("finished", 0), f'"stop" ends it: {end}')


@on_board
def test_picture_of_a_program(computer):
    """On the board this also shows that a program can map both, with memory protection."""
    computer.write_file("/tmp/draw-picture.prog", program_file("draw-picture"))
    palette = read_block(computer, "palette")
    with computer.open_database("/dev/screen/settings") as settings:
        width, height = settings["width"], settings["height"]
        sizes = {(settings[f"modes/{i}/width"], settings[f"modes/{i}/height"]) for i in settings.keys("modes")}
    other = (800, 600) if (width, height) != (800, 600) else (848, 480)
    others = [other] + [size for size in [GAME] if size in sizes]
    try:
        draw(computer, width, height)
        for size in others:
            set_size(computer, *size)
            black = Picture(*size, bytes(size[0] * size[1]), [(0, 0, 0)])
            check_picture(computer, black)  # after a change of size
            draw(computer, *size)
    finally:
        set_size(computer, width, height)
        with computer.open_block("/dev/screen/palette", WRITE) as block:
            block.write(0, palette)
    with computer.open_database("/dev/screen/settings") as settings:
        size = settings["width"], settings["height"]
    check(size == (width, height), f"the old size is back: {size}")


def check_screenshot(computer, size):
    """Of swap-pictures.c: one color in all of the picture, or it was copied half drawn. Returns it."""
    shot = read_block(computer, "screenshot")
    check(len(shot) == size + PALETTE_BYTES, f"the screenshot has {len(shot)} bytes")
    colors = set(shot[:size])
    check(len(colors) == 1 and 0 not in colors, f"all of it has one color: {sorted(colors)}")
    check(shot[size:] == read_block(computer, "palette"), "and then comes the palette")
    return colors.pop()


def count_swaps(computer):
    """In a second."""
    start, before = time.monotonic(), int(computer.value("screen.swaps").text)
    time.sleep(MEASURE_S)
    return (int(computer.value("screen.swaps").text) - before) / (time.monotonic() - start)


@on_board
def test_two_pictures(computer):
    """A program draws in the one that doesn't show, and waits for each frame."""
    computer.write_file("/tmp/swap-pictures.prog", program_file("swap-pictures"))
    with computer.open_database("/dev/screen/settings") as settings:
        size = settings["width"] * settings["height"]
    try:
        program = computer.start_program("/tmp/swap-pictures.prog", pipes=("output",))
        program.wait_output("ready\n", soon())
        swaps = count_swaps(computer)
        check(50 < swaps < 65, f"{swaps:.1f} swaps per second")
        first, second = check_screenshot(computer, size), check_screenshot(computer, size)
        check(first != second, f"it goes on after a screenshot: {first}, {second}")
        program.ask_to_stop()
        end = program.wait(soon())
        check(end == Ended("finished", 0), f'"stop" ends it: {end}')
    finally:
        with computer.open_database("/dev/screen/settings", WRITE) as settings:
            settings["pictures"] = 1
