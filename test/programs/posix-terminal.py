"""Runs a program of Linux in a new terminal of 80 x 24, and does what the program asks there, as
test/kernel/posix-terminal.c does on our system: "\\1type 6162\\2" types these bytes, "later" in its place does it after
0.3 s, and "\\1size 100 30\\2" changes the size, or "resize" after 0.3 s. The program keeps this script's output as its own, and the result is the
program's. What else it writes in the terminal goes to the error output."""
import fcntl
import os
import pty
import re
import struct
import sys
import termios
import time


def set_size(terminal, columns, rows):
    fcntl.ioctl(terminal, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))


def obey(terminal, request):
    what, *values = request.decode().split()
    if what in ("later", "resize"):
        time.sleep(0.3)
    if what in ("type", "later"):
        os.write(terminal, bytes.fromhex(values[0]))
    else:
        set_size(terminal, int(values[0]), int(values[1]))


def main():
    output = os.dup(1)
    os.set_inheritable(output, True)
    go_read, go_write = os.pipe()
    child, terminal = pty.fork()
    if child == 0:
        os.close(go_write)
        os.read(go_read, 1)
        os.dup2(output, 1)
        os.execv(sys.argv[1], [os.path.basename(sys.argv[1])])
    set_size(terminal, 80, 24)
    os.write(go_write, b"x")
    text = b""
    while True:
        try:
            piece = os.read(terminal, 4096)
        except OSError:  # nobody has the terminal open any more
            break
        text += piece
        while request := re.search(rb"\x01([^\x02]*)\x02", text):
            obey(terminal, request[1])
            text = text[:request.start()] + text[request.end():]
    result = os.waitstatus_to_exitcode(os.waitpid(child, 0)[1])
    if result != 0:
        sys.stderr.write(f"{text.decode(errors='replace')}\nresult {result}\n")
    sys.exit(result != 0)


main()
