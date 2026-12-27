"""Measure the Nano's Ethernet: data over a cable between this Raspberry Pi and the board, with
bringup/eth.

Usage: python measure.py <port> [--damage | cable]
  --damage  makes one short run and changes one byte of what the PC sends, to test the board's
            checker: it must count exactly one, and the result must be "failed".
  cable     somebody at the board unplugs the cable three times, and presses BOOT after Ethernet
            stops. The script says when.
Exit status: 0 on "RESULT: ok": no wrong byte, no lost connection, and each single direction fast
enough. The commands are described in ../wifi/main/server.h and main/control.h.
"""
import pathlib
import queue
import re
import socket
import subprocess
import sys
import time

import serial

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "wifi"))
import pc as wifi  # noqa: E402
from pc import Failure  # noqa: E402

INTERFACE = "eth0"
PC_ADDRESS, BOARD_ADDRESS = "10.42.0.1", "10.42.0.2"
CONTROL_PORT = 5002
PROFILE_COMMAND = (
    f"sudo nmcli connection add type ethernet ifname {INTERFACE} con-name nano ipv4.method manual "
    f"ipv4.addresses {PC_ADDRESS}/24 ipv4.never-default yes ipv6.method disabled"
)

wifi.MIN_MB_PER_S = 6
wifi.READY_TIMEOUT_S = 30
SHORT_SECONDS = 2
PINGS = 20
UNPLUGGINGS = 3
# The PC takes its address away when the link falls, and some seconds to bring it back.
ADDRESS_TIMEOUT_S = 15
HAND_TIMEOUT_S = 120
LINK_TIMEOUT_S = 15

COUNTERS = ("rx_errors", "tx_errors", "rx_dropped")


class Log(wifi.Log):
    """Also queues the lines that tell what happens to the link and to BOOT."""

    EVENTS = ("LINK up", "LINK down", "PRESS BOOT", "BOOT works")

    def __init__(self, port):
        super().__init__(port)
        self.events = queue.Queue()

    def take(self, line):
        super().take(line)
        for event in self.EVENTS:
            if line.startswith(event):
                self.events.put(event)

    def wait_for(self, wanted, seconds):
        """Events before the wanted one are skipped: a plug may bounce."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.check()
            try:
                if self.events.get(timeout=0.2) == wanted:
                    return
            except queue.Empty:
                pass
        raise Failure(f'no "{wanted}" from the board within {seconds} s')

    def forget_events(self):
        while not self.events.empty():
            self.events.get_nowait()


def wait_address():
    end = time.monotonic() + ADDRESS_TIMEOUT_S
    while time.monotonic() < end:
        shown = subprocess.run(["ip", "-4", "-o", "addr", "show", INTERFACE], capture_output=True, text=True)
        if f" {PC_ADDRESS}/" in shown.stdout:
            return
        time.sleep(0.2)
    raise Failure(f"{INTERFACE} doesn't have the address {PC_ADDRESS}. If it has no profile yet:\n"
                  f"  {PROFILE_COMMAND}")


def connect():
    """The connection for commands. The address may be there before packets go through."""
    wait_address()
    end = time.monotonic() + ADDRESS_TIMEOUT_S
    while True:
        try:
            return wifi.Commands(BOARD_ADDRESS)
        except OSError as error:
            if time.monotonic() > end:
                raise Failure(f"no connection to the board: {error!r}") from None
            time.sleep(0.5)


def close(commands):
    """Both, or the socket stays open and the board waits for its next command."""
    commands.lines.close()
    commands.socket.close()


def ping():
    done = subprocess.run(["ping", "-c", str(PINGS), "-i", "0.2", BOARD_ADDRESS], capture_output=True,
                          text=True)
    print("ping: " + "; ".join(done.stdout.strip().splitlines()[-2:]), flush=True)
    if not re.search(r"\b0% packet loss", done.stdout):
        raise Failure("pings were lost")


def read_counters():
    folder = pathlib.Path("/sys/class/net") / INTERFACE / "statistics"
    return {name: int((folder / name).read_text()) for name in COUNTERS}


def run(commands, stream, direction, seconds, **options):
    before = read_counters()
    ok = wifi.transfer(BOARD_ADDRESS, commands, stream, direction, seconds, **options)
    grown = {name: count - before[name] for name, count in read_counters().items()}
    print("  PC's counters: " + ", ".join(f"{name} +{count}" for name, count in grown.items()),
          flush=True)
    return ok


def short_run(stream):
    commands = connect()
    ok = run(commands, stream, "both", SHORT_SECONDS)
    close(commands)
    return ok


def control(command):
    with socket.create_connection((BOARD_ADDRESS, CONTROL_PORT), wifi.TIMEOUT_S) as connection:
        connection.sendall(f"{command}\n".encode())
        answer = connection.makefile("r", encoding="ascii").readline().strip()
    if answer != "OK":
        raise Failure(f'the board answered "{answer}" to {command}')


def ask(what):
    print(f"\n>>> {what}\a", flush=True)


def test_speed(log, stream):
    ping()
    commands = connect()
    ok = True
    for direction in wifi.DIRECTIONS:
        ok = run(commands, stream, direction, wifi.SECONDS) and ok
        log.check()
    close(commands)
    return ok


def test_cable(log, stream):
    ok = True
    for i in range(1, UNPLUGGINGS + 1):
        log.forget_events()
        ask(f"{i} of {UNPLUGGINGS}: pull the Ethernet cable out")
        log.wait_for("LINK down", HAND_TIMEOUT_S)
        ask("put it back")
        log.wait_for("LINK up", HAND_TIMEOUT_S)
        ok = short_run(stream) and ok

    print("\nstopping and starting Ethernet, without hands", flush=True)
    log.forget_events()
    control("RESTART")
    log.wait_for("LINK up", LINK_TIMEOUT_S)
    ok = short_run(stream) and ok

    log.forget_events()
    control("STOP")
    log.wait_for("PRESS BOOT", LINK_TIMEOUT_S)
    ask("press BOOT once and release it, within 30 s")
    log.wait_for("BOOT works", HAND_TIMEOUT_S)
    ask("thank you: don't press it again")
    log.wait_for("LINK up", LINK_TIMEOUT_S)
    return short_run(stream) and ok


def test(log, mode):
    stream = wifi.Stream()
    log.wait_ready()
    commands = connect()
    commands.send("TABLE")
    crc = int(commands.answer("TABLE")[0], 16)
    if crc != stream.crc:
        raise Failure(f"the tables differ: board {crc:08x}, PC {stream.crc:08x}")
    if mode == "--damage":
        return run(commands, stream, "receive", SHORT_SECONDS, damaged=True)
    close(commands)
    return test_cable(log, stream) if mode == "cable" else test_speed(log, stream)


def main():
    mode = sys.argv[2] if len(sys.argv) == 3 else None
    if len(sys.argv) not in (2, 3) or mode not in (None, "--damage", "cable"):
        sys.exit(__doc__)
    with serial.Serial(sys.argv[1], wifi.BAUD, timeout=0.1) as port:
        wifi.reset(port)
        log = Log(port)
        log.start()
        try:
            ok = test(log, mode)
            log.check()
        except (Failure, OSError) as failure:
            print(f"FAILED: {failure}")
            ok = False
        log.stop()  # before the port closes under it
        print(f"RESULT: {'ok' if ok else 'failed'}", flush=True)
        return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
