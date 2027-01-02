"""Ported programs. In a pty, where the test is the terminal, started by our shell, on both: all else about the
terminal is in test/kernel/posix-terminal.c. And a server, which the PC visits: the rest of the sockets is in
test/kernel/posix-sockets.c."""
import importlib.util
import socket
from pathlib import Path

from pc_link import Emulator, Ended
from pc_link.user_test import check, on_board, program_file, soon

spec = importlib.util.spec_from_file_location("shell_tests", Path(__file__).with_name("shell.py"))
shell = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shell)

ASKS = "/tmp/asks"


@on_board
def test_one_key(computer):
    computer.write_file(ASKS, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        t.type(f"{ASKS} k\r")
        t.wait("which key? ")
        t.type("x")  # without Enter, and without an echo
        t.wait("<x>\r\n")
        t.wait_line("")
        t.type(f"{ASKS} k\r")
        t.wait("which key? ")
        t.type("\r")
        t.wait("<\r\n>\r\n")
        t.wait_line("")


@on_board
def test_new_size(computer):
    """It waits for a key, and hears of each new size meanwhile."""
    computer.write_file(ASKS, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        t.type(f"{ASKS} w\r")
        t.wait("size 80 x 24\r\n")
        t.resize(100, 30)
        t.wait("size 100 x 30\r\n")
        t.resize(90, 20)
        t.wait("size 90 x 20\r\n")
        t.type("x")
        t.wait("bye\r\n")


@on_board
def test_ctrl_c(computer):
    computer.write_file(ASKS, program_file("posix-terminal"))
    with shell.terminal(computer) as t:
        t.type(f"{ASKS} k\r")
        t.wait("which key? ")
        t.type("\x03")  # it ends, and the shell says nothing
        t.wait_line("")


def read_exactly(visitor, size):
    """Less only at the end of the connection."""
    got = b""
    while len(got) < size and (piece := visitor.recv(size - len(got))):
        got += piece
    return got


@on_board
def test_server(computer):
    """Two visitors at once. The emulator's network is the PC's own; to the board the PC has no way but the cable."""
    if not isinstance(computer, Emulator):
        return
    with socket.socket() as one:
        one.bind(("127.0.0.1", 0))
        port = one.getsockname()[1]
    computer.write_file("/tmp/serve", program_file("posix-serve"))
    server = computer.start_program("/tmp/serve", str(port), pipes=("output",))
    server.wait_output("serving\n", soon())
    with socket.create_connection(("127.0.0.1", port), soon()) as first, \
            socket.create_connection(("127.0.0.1", port), soon()) as second:
        first.sendall(b"half a ")
        for visitor, rest, answer in ((second, b"the second\n", b"the second\n"),
                                      (first, b"line\nand another\n", b"half a line\nand another\n")):
            visitor.sendall(rest)
            got = read_exactly(visitor, len(answer))
            check(got == answer, f"what came back: {got}")
    text = server.wait_output("one has gone\none has gone\n", soon())
    check(text.startswith("127.0.0.1 has come\n" * 2), f"who came: {text}")
    server.ask_to_stop()
    end = server.wait(soon())
    check(end == Ended("stopped", None), f"it ends by the stop: {end}")
