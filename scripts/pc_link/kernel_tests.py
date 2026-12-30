"""The kernel's own tests: finds their files, and sends them to a computer, which runs them. A test is not in the
kernel. Description: doc/internals/pc-tool.md, "The kernel's tests"."""
import pathlib
import struct

from .library import ROOT
from .link import REQUEST_S, LinkEnded, LinkError, Refused
from .resources import PIECE, _in_order

LIST = ROOT / "test/tests.txt"
# Not in the list: only the tests of all this ask for it.
NOT_LISTED = {"fails": "test/build/fails.c"}


def find_source(name):
    """The source of a test, such as crash:write."""
    base = name.partition(":")[0]
    files = dict(NOT_LISTED)
    for line in LIST.read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            words = line.split(None, 2)
            files.setdefault(words[0].partition(":")[0], words[1])
    if base not in files:
        raise LinkError(f"no test {base}; they are in {LIST}")
    return files[base]


def find_file(folder, name):
    """The file of a test for an emulator, in this folder with all of them."""
    file = (pathlib.Path(folder) / find_source(name)).with_suffix(".test")
    if not file.exists():
        raise LinkError(f"{file} doesn't exist: run make test-build, if the test isn't only for the Nano")
    return file


def read_test(file):
    """Its build, and what the kernel gets."""
    data = file.read_bytes()
    if data[:4] != b"2TST":
        raise LinkError(f"{file} isn't a test")
    size = struct.unpack_from("<I", data, 4)[0]
    return data[8:8 + size].decode(), data[8 + size:]


def call(computer, name, *arguments, **options):
    """One of the calls of kernel/pc-link/loaded-test.h. Its reason is in the `said` of Refused."""
    try:
        return computer.link.call(name, *arguments, **options)
    except Refused as error:
        raise Refused(error.name, error.text, error.results[0] if error.results else "") from None


def restart_empty(computer):
    """Restarts it, and then only the PC link starts. The link ends: join the computer again."""
    try:
        call(computer, "restart_empty")
    except LinkEnded:
        pass


def start_rest(computer, seconds=REQUEST_S):
    """After an empty start: starts all that it left out."""
    call(computer, "start_rest", seconds=seconds)


def send_test(computer, name, build, size, make):
    """Puts a test in the computer's memory, where it takes `size` bytes. make: gives what goes there, not longer
    than that, for the address that the kernel chose."""
    link = computer.link
    _, address = call(computer, "test_begin", size, build, about=name)
    data = make(address)
    for _ in _in_order(lambda start: link.begin("test_write", start, data[start:start + PIECE], about=name),
                       range(0, len(data), PIECE)):
        pass


def run_test(computer, file, argument="", seconds=None):
    """For an emulator: sends it, runs it and waits for its end. Refused with ERROR_TEST_FAILED: a check failed."""
    build, data = read_test(file)
    send_test(computer, file.name, build, len(data), lambda address: data)
    call(computer, "test_run", argument, seconds=seconds, about=file.name)
