"""The try-out programs of our libraries: each says what it does, and ends with "all done"."""
from pc_link import Ended
from pc_link.user_test import check, program_file, soon


def check_try_out(computer, name, *arguments):
    """Returns what it wrote."""
    path = f"/tmp/{name}.prog"
    computer.write_file(path, program_file(name))
    program = computer.start_program(path, *arguments, pipes=("output",))
    text = program.wait_output("all done\n", soon())
    end = program.wait(soon())
    check(end == Ended("finished", 0), f"{name} ends well: {end}")
    return text


def test_res2h(computer):
    text = check_try_out(computer, "try-res2h")
    for line in ("cards = 2", "Two of Hearts", "The file has 33 bytes; it should be 33.", "3", "yes", "52", "gone"):
        check(line in text.splitlines(), f"{line!r} in what it wrote: {text}")


def test_folders(computer):
    text = check_try_out(computer, "try-folders", "/")
    for line in ("/ has:", "  tmp  folder  0 bytes"):
        check(any(x.startswith(line) for x in text.splitlines()), f"{line!r} in what it wrote: {text}")
