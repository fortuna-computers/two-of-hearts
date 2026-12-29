"""Measure the Nano's Wi-Fi: data between this PC and the board through the router, with bringup/wifi.

Usage: python pc.py <port> [--damage]
  --damage  makes one short run and changes one byte of what the PC sends, to test the board's
            checker: it must count exactly one, and the result must be "failed".
Exit status: 0 on "RESULT: ok": three connections, no wrong byte, no lost connection, and each single
direction fast enough. After them, 30 s of silence and one more download, whose speed is only shown.
The commands are described in main/server.h, the data in main/table.h.
"""
import pathlib
import queue
import socket
import subprocess
import sys
import threading
import time
import zlib

import serial

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
from log import BAUD, reset, verdict  # noqa: E402

COMMAND_PORT, DATA_PORT = 5000, 5001
SECONDS = 10
DIRECTIONS = ("send", "receive", "both")  # the Nano's
DAMAGE_SECONDS = 2
SILENCE_S = 30  # before the late download: some were slow only half a minute after connecting
MIN_MB_PER_S = 2
CONNECTIONS = 3
READY_TIMEOUT_S = 90
TIMEOUT_S = 15

TABLE_SIZE = 262139
PIECE = 16384


class Failure(Exception):
    pass


class Log(threading.Thread):
    """Copies the board's log to the terminal and keeps what matters of it."""

    def __init__(self, port):
        super().__init__()
        self.port = port
        self.address = None
        self.connections = 0
        self.lost = 0
        self.state = queue.Queue()  # "ready" or "failed", once each
        self.stopping = threading.Event()

    def run(self):
        pending = b""
        while not self.stopping.is_set():
            pending += self.port.read(self.port.in_waiting or 1)
            *lines, pending = pending.split(b"\n")
            for raw in lines:
                self.take(raw.decode("utf-8", "replace").rstrip("\r"))

    def stop(self):
        self.stopping.set()
        self.join()

    def take(self, line):
        print(f"  | {line}", flush=True)
        if line.startswith("ADDRESS "):
            self.address = line.split()[1]
        elif line.startswith("connected: "):
            self.connections += 1
        elif line.startswith("LOST"):
            self.lost += 1
        elif line == "READY":
            self.state.put("ready")
        elif verdict(line) is False:
            self.state.put("failed")

    def wait_ready(self):
        try:
            state = self.state.get(timeout=READY_TIMEOUT_S)
        except queue.Empty:
            raise Failure(f"the board wasn't ready within {READY_TIMEOUT_S} s") from None
        if state != "ready":
            raise Failure("the board failed before the data: see its log")

    def check(self):
        if not self.state.empty():
            raise Failure("the board stopped: see its log")


def make_table():
    noise = 1
    table = bytearray()
    while len(table) < TABLE_SIZE:
        noise ^= noise << 13 & 0xFFFFFFFF
        noise ^= noise >> 17
        noise ^= noise << 5 & 0xFFFFFFFF
        table += noise.to_bytes(4, "little")
    return bytes(table[:TABLE_SIZE])


class Stream:
    """The noise from any position on. The table's start is repeated after its end."""

    def __init__(self):
        self.table = make_table()
        self.crc = zlib.crc32(self.table)
        self.longer = self.table + self.table[:PIECE]

    def at(self, position, size):
        start = position % TABLE_SIZE
        return self.longer[start:start + size]


class Commands:
    def __init__(self, address):
        self.socket = socket.create_connection((address, COMMAND_PORT), TIMEOUT_S)
        self.lines = self.socket.makefile("r", encoding="ascii")

    def close(self):
        self.lines.close()
        self.socket.close()

    def send(self, line):
        self.socket.sendall(f"{line}\n".encode())

    def answer(self, start):
        line = self.lines.readline().rstrip("\n")
        if not line.startswith(start):
            raise Failure(f'the board answered "{line}" instead of {start}')
        return line.split()[1:]


class Sender(threading.Thread):
    def __init__(self, data, stream, seconds, damaged):
        super().__init__()
        self.data, self.stream, self.seconds, self.damaged = data, stream, seconds, damaged
        self.bytes = 0
        self.error = None

    def run(self):
        end = time.monotonic() + self.seconds
        try:
            while time.monotonic() < end:
                piece = self.stream.at(self.bytes, PIECE)
                if self.damaged and self.bytes == 10 * PIECE:
                    piece = piece[:100] + bytes([piece[100] ^ 0x10]) + piece[101:]
                self.data.sendall(piece)
                self.bytes += len(piece)
            self.data.shutdown(socket.SHUT_WR)
        except OSError as error:
            self.error = error


class Receiver(threading.Thread):
    def __init__(self, data, stream):
        super().__init__()
        self.data, self.stream = data, stream
        self.bytes = self.wrong = 0
        self.error = None

    def run(self):
        try:
            while piece := self.data.recv(PIECE):
                right = self.stream.at(self.bytes, len(piece))
                if piece != right:
                    self.wrong += sum(a != b for a, b in zip(piece, right))
                self.bytes += len(piece)
        except OSError as error:
            self.error = error


def report(name, sent, received, wrong, seconds, must_be_fast):
    speed = received / 1e6 / seconds
    problems = []
    if received != sent:
        problems.append(f"sent {sent} bytes but {received} arrived")
    if wrong:
        problems.append("wrong data")
    if must_be_fast and speed < MIN_MB_PER_S:
        problems.append(f"under {MIN_MB_PER_S} MB/s")
    print(f"  {name:8} {received / 1e6:6.2f} MB  {speed:5.2f} MB/s  wrong bytes: {wrong}"
          f"{'  <- ' + ', '.join(problems) if problems else ''}", flush=True)
    return not problems


def transfer(address, commands, stream, direction, seconds, damaged=False, slow_fails=True):
    """One run. True if it passes."""
    commands.send(f"RUN {direction} {seconds}")
    commands.answer("GO")
    threads = []
    with socket.create_connection((address, DATA_PORT), TIMEOUT_S) as data:
        start = time.monotonic()
        sender = Sender(data, stream, seconds, damaged)
        receiver = Receiver(data, stream)
        if direction != "receive":
            threads.append(receiver)
        if direction != "send":
            threads.append(sender)
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        for thread in threads:
            if thread.error:
                raise Failure(f"the data connection: {thread.error!r}")
        board_sent, board_received, board_wrong = map(int, commands.answer("DONE"))
        # The board answers after reading to the end, so this includes emptying the buffers.
        took = time.monotonic() - start
    print(f"{direction}, {seconds} s", flush=True)
    must_be_fast = slow_fails and direction != "both"
    ok = True
    if direction != "receive":
        ok = report("to PC", board_sent, receiver.bytes, receiver.wrong, took, must_be_fast)
    if direction != "send":
        ok = report("to board", sender.bytes, board_received, board_wrong, took, must_be_fast) and ok
    return ok


def late_download(address, commands, stream):
    """Its speed is only shown. True if the data is right."""
    commands.close()  # the board would close it during the silence
    print(f"{SILENCE_S} s of silence, then the late download", flush=True)
    time.sleep(SILENCE_S)
    return transfer(address, Commands(address), stream, "receive", SECONDS, slow_fails=False)


def ping(address, count=20):
    """Only information."""
    done = subprocess.run(["ping", "-c", str(count), "-i", "0.2", address], capture_output=True, text=True)
    print("ping: " + "; ".join(done.stdout.strip().splitlines()[-2:]), flush=True)


def test(log, damaged):
    stream = Stream()
    log.wait_ready()
    if log.connections != CONNECTIONS:
        raise Failure(f"{log.connections} connections instead of {CONNECTIONS}")
    if not damaged:
        ping(log.address)
    commands = Commands(log.address)
    commands.send("TABLE")
    crc = int(commands.answer("TABLE")[0], 16)
    if crc != stream.crc:
        raise Failure(f"the tables differ: board {crc:08x}, PC {stream.crc:08x}")
    ok = True
    if damaged:
        ok = transfer(log.address, commands, stream, "receive", DAMAGE_SECONDS, True)
    else:
        for direction in DIRECTIONS:
            ok = transfer(log.address, commands, stream, direction, SECONDS) and ok
            log.check()
        ok = late_download(log.address, commands, stream) and ok
        log.check()
    if log.lost:
        raise Failure(f"the Wi-Fi connection fell {log.lost} times")
    return ok


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["--damage"]):
        sys.exit(__doc__)
    with serial.Serial(sys.argv[1], BAUD, timeout=0.1) as port:
        reset(port)
        log = Log(port)
        log.start()
        try:
            ok = test(log, "--damage" in sys.argv)
        except (Failure, OSError) as failure:
            print(f"FAILED: {failure}")
            ok = False
        log.stop()  # before the port closes under it
        print(f"RESULT: {'ok' if ok else 'failed'}", flush=True)
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
