#!/usr/bin/env python3
"""How fast the Nano's driver network is over Wi-Fi, or with --net the whole of /net, with this PC on the other side:
make nano-speed, which needs bringup/wifi/network.txt. Runs the test network-speed or net-speed on the board and measures it with bringup/wifi/pc.py.

It ends with "RESULT: ok" if no byte was wrong and no connection was lost, whatever the speed."""
import argparse
import concurrent.futures
import pathlib
import re
import socket
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path[:0] = [str(ROOT / "scripts"), str(ROOT / "bringup/wifi")]
import pc  # noqa: E402
from pc_link import LinkError, board_tests  # noqa: E402
from pc_link.computer import DEFAULT_PORT  # noqa: E402

DRIVER_TEST = "network-speed"
NET_TEST = "net-speed"  # the same through /net
TEST_S = 330  # it ends by itself after 300
JOINED_S = 90
PINGS = 50
PING_EVERY_S = 0.2  # so they take as long as a run
STALLED = 3
FULL_S = 3  # a connection that takes nothing for so long is full


def start_pings(address):
    return subprocess.Popen(["ping", "-c", str(PINGS), "-i", str(PING_EVERY_S), address],
                            stdout=subprocess.PIPE, text=True)


def show_pings(when, pings):
    output = pings.communicate()[0]
    times = [float(time) for time in re.findall(r"time=([\d.]+) ms", output)]
    if not times:
        print(f"ping {when}: no answer", flush=True)
        return
    print(f"ping {when}: {sum(times) / len(times):.1f} ms on average, {max(times):.1f} the worst, "
          f"{len(times)} of {PINGS} answered", flush=True)


def show_memory(commands, when):
    commands.send("MEMORY")
    free, lowest, dma = map(int, commands.answer("MEMORY"))
    print(f"internal RAM {when}: {free} bytes free, {dma} of them for DMA, {lowest} at the lowest so far", flush=True)


def measure(address, commands, stream):
    """The three ways. True if all the data is right."""
    show_memory(commands, "before")
    show_pings("while idle", start_pings(address))
    ok = True
    for way in pc.DIRECTIONS:
        pings = start_pings(address) if way == "send" else None
        ok = pc.transfer(address, commands, stream, way, pc.SECONDS, slow_fails=False) and ok
        if pings:
            show_pings("while sending", pings)
        show_memory(commands, f"after {way}")
    return ok


def fill(connection, stream):
    """Sends until it takes no more."""
    connection.settimeout(FULL_S)
    sent = 0
    try:
        while True:
            sent += connection.send(stream.at(sent, pc.PIECE))
    except TimeoutError:
        pass


def measure_stalled(address, commands, stream):
    """Connections whose data the board never reads."""
    show_memory(commands, "before")
    connections = []
    try:
        for count in range(1, STALLED + 1):
            commands.send("STALL")
            commands.answer("GO")
            connections.append(socket.create_connection((address, pc.DATA_PORT), pc.TIMEOUT_S))
            commands.answer("STALLED")
            try:
                fill(connections[-1], stream)
                show_memory(commands, f"with {count} stalled")
            except OSError as error:
                raise pc.Failure(f"with {count} stalled the board stopped answering: {error}") from error
        commands.send("RELEASE")
        commands.answer("RELEASED")
        show_memory(commands, "after closing them")
    finally:
        for connection in connections:
            connection.close()
    return True


def use(address, options):
    stream = pc.Stream()
    commands = pc.Commands(address)
    try:
        commands.send("TABLE")
        crc = int(commands.answer("TABLE")[0], 16)
        if crc != stream.crc:
            raise pc.Failure(f"the tables differ: board {crc:08x}, PC {stream.crc:08x}")
        if options.damage:
            ok = pc.transfer(address, commands, stream, "receive", pc.DAMAGE_SECONDS, True, slow_fails=False)
        elif options.stalled:
            ok = measure_stalled(address, commands, stream)
        else:
            ok = measure(address, commands, stream)
        commands.send("END")
        return ok
    finally:
        commands.close()


def run(options):
    board_tests.flash_if_needed(options.port)
    board = board_tests.start_board(options.port)
    with concurrent.futures.ThreadPoolExecutor(1) as pool:
        try:
            first = len(board.log)
            test = NET_TEST if options.net else DRIVER_TEST
            board_tests.send_test(board, test)
            running = pool.submit(board_tests.start_test, board, test, TEST_S)
            try:
                line = board.wait_log("test: ADDRESS ", JOINED_S, first)
                ok = use(line.split()[-1], options)
                running.result(pc.TIMEOUT_S)  # the board's own checks, such as a Wi-Fi that fell
                return ok
            except BaseException:
                print("\n".join(f"  | {line}" for line in board_tests.read_output(board, first)))
                raise
        finally:
            board.close()  # whoever still waits for it gets an exception


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default=DEFAULT_PORT)
    parser.add_argument("--net", action="store_true", help="through /net, as programs, in place of only the driver")
    what = parser.add_mutually_exclusive_group()
    what.add_argument("--damage", action="store_true",
                      help="only a short run with one changed byte: exactly one must be counted, and the result be failed")
    what.add_argument("--stalled", action="store_true",
                      help=f"only the internal RAM that up to {STALLED} connections take whose data nobody reads")
    options = parser.parse_args()
    if options.net and options.stalled:
        parser.error("--stalled is only for the driver")
    try:
        ok = run(options)
    except (pc.Failure, LinkError, OSError, concurrent.futures.TimeoutError) as error:
        print(f"FAILED: {type(error).__name__}: {error}")
        ok = False
    print(f"RESULT: {'ok' if ok else 'failed'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
