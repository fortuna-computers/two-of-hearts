"""Measure the Type-C port: numbered blocks between the PC and the board, with bringup/serial.

Usage: python pc.py <port> [--damage]
  --damage  makes one short run and damages a byte, drops a block and repeats one in what the PC sends, to test the
            board's checker: it must count one of each, and the result must be "failed".
Exit status: 0 on "RESULT: ok", when the runs at 3 Mbit/s had no error and were fast enough.
The protocol is described in main/main.c, the blocks in main/block.h.
"""
import array
import fcntl
import pathlib
import struct
import sys
import threading
import time
import zlib

import serial

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))
from log import BAUD as CONSOLE_BAUD, reset, verdict  # noqa: E402

TARGET_BAUD = 3000000
RUNS = [(TARGET_BAUD, 20), (2000000, 5), (1000000, 5)]  # speed, seconds
DIRECTIONS = ("to-pc", "to-board", "both")
PLAN = [(baud, direction, seconds) for baud, seconds in RUNS for direction in DIRECTIONS]
DAMAGE_PLAN = [(TARGET_BAUD, "both", 5)]
MIN_KB_PER_S = 270  # of the 300 that 3 Mbit/s can carry

MARK = b"ToH2"
BLOCK_SIZE = 256
NOISE_WORDS = 61
CRC_CHECK = 0xCBF43926  # the CRC32 of "123456789"

# The same in main.c.
SETTLE_S = 0.1
END_S = 1

TIOCGICOUNT = 0x545D
KERNEL_COUNTS = {"frame": 6, "overrun": 7, "buffer_overrun": 10}  # places in its struct


class Failure(Exception):
    pass


def make_block(number):
    noise = number + 1
    words = []
    for _ in range(NOISE_WORDS):
        noise ^= noise << 13 & 0xFFFFFFFF
        noise ^= noise >> 17
        noise ^= noise << 5 & 0xFFFFFFFF
        words.append(noise)
    body = struct.pack(f"<4sI{NOISE_WORDS}I", MARK, number, *words)
    return body + struct.pack("<I", zlib.crc32(body))


def damage(blocks):
    """One damaged byte, one block dropped, one sent twice."""
    broken = bytearray(blocks[100])
    broken[128] ^= 0x10
    return blocks[:100] + [bytes(broken)] + blocks[101:200] + blocks[201:301] + blocks[300:]


def check(data):
    """Count what arrived, as main/block.c does."""
    counts = dict.fromkeys(("good", "missing", "repeated", "bad_crc", "skipped"), 0)
    position = next_number = bad_since_good = 0
    while True:
        start = data.find(MARK, position)
        if start < 0 or len(data) - start < BLOCK_SIZE:
            counts["skipped"] += len(data) - position
            return counts
        counts["skipped"] += start - position
        block = data[start:start + BLOCK_SIZE]
        number, = struct.unpack_from("<I", block, 4)
        crc, = struct.unpack_from("<I", block, BLOCK_SIZE - 4)
        if crc != zlib.crc32(block[:-4]):
            counts["bad_crc"] += 1
            bad_since_good += 1
            counts["skipped"] += 1
            position = start + 1
            continue
        position = start + BLOCK_SIZE
        if number < next_number:
            counts["repeated"] += 1
            continue
        counts["missing"] += max(0, number - next_number - bad_since_good)
        counts["good"] += 1
        next_number = number + 1
        bad_since_good = 0


def kernel_counts(port):
    """What Linux counted for this port, or None if its driver doesn't count."""
    counters = array.array("i", [0] * 20)
    try:
        fcntl.ioctl(port.fileno(), TIOCGICOUNT, counters)
    except OSError:
        return None
    return {name: counters[place] for name, place in KERNEL_COUNTS.items()}


def wait_line(port, start, seconds):
    """The first line that begins with start. A failure shows the lines that came instead."""
    deadline = time.monotonic() + seconds
    pending = b""
    others = []
    while time.monotonic() < deadline:
        pending += port.read(1)
        if not pending.endswith(b"\n"):
            continue
        line = pending.decode("utf-8", "replace").rstrip()
        pending = b""
        if line.startswith(start):
            return line
        others.append(line)
        if line.startswith("FAILED") or verdict(line) is False:
            raise Failure("the board failed:\n" + "\n".join(others))
    raise Failure(f"no {start} from the board within {seconds} s, but:\n" + "\n".join(others))


def read_until(port, end, chunks):
    while time.monotonic() < end:
        chunks.append(port.read(port.in_waiting or 1))


def write_until(port, start, end, blocks, sent):
    time.sleep(max(0, start - time.monotonic()))
    for block in blocks:
        if time.monotonic() >= end:
            return
        port.write(block)
        sent.append(1)


def transfer(port, baud, direction, seconds, blocks):
    """One run. Returns the PC's received bytes, how many blocks it sent, and both counts."""
    port.write(f"RUN {baud} {direction} {seconds}\n".encode())
    wait_line(port, "GO", 2)
    port.baudrate = baud
    start = time.monotonic() + SETTLE_S
    end = start + seconds + END_S
    before = kernel_counts(port)
    chunks, sent = [], []
    threads = [threading.Thread(target=read_until, args=(port, end, chunks))]
    if direction != "to-pc":
        threads.append(threading.Thread(target=write_until,
                                        args=(port, start, start + seconds, blocks, sent)))
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    after = kernel_counts(port)
    port.baudrate = CONSOLE_BAUD
    line = wait_line(port, "COUNTS", 5)
    board = {name: int(value) for name, value in (item.split("=") for item in line.split()[1:])}
    kernel = before and {name: after[name] - before[name] for name in before}
    return b"".join(chunks), len(sent), board, kernel


def report(name, sent, counts, others, seconds):
    """Print one direction. True if nothing was lost, damaged or repeated, and it was fast."""
    # A receiver can't see what was lost after the last block it got.
    lost_at_end = max(0, sent - counts["good"] - counts["missing"] - counts["bad_crc"])
    errors = {name: counts[name] for name in ("missing", "repeated", "bad_crc", "skipped")}
    errors["missing"] += lost_at_end
    errors.update(others or {})
    size = counts["good"] * BLOCK_SIZE
    speed = size / 1000 / seconds
    listed = " ".join(f"{name}={count}" for name, count in errors.items())
    print(f"  {name:8} {size / 1e6:6.2f} MB {speed:4.0f} KB/s  sent={sent} "
          f"good={counts['good']} {listed}", flush=True)
    return not any(errors.values()) and speed >= MIN_KB_PER_S


def test(port, baud, direction, seconds, damaged):
    blocks = []
    if direction != "to-pc":
        # Made before the run, so that Python only has to write them.
        blocks = [make_block(n) for n in range(int(baud / 10 * seconds / BLOCK_SIZE * 1.05))]
        if damaged:
            blocks = damage(blocks)
    data, sent, board, kernel = transfer(port, baud, direction, seconds, blocks)
    print(f"{baud} bit/s, {direction}, {seconds} s (the board's real speed: {board['baud']})")
    ok = True
    if direction != "to-board":
        ok = report("to PC", board["sent"], check(data), kernel, seconds)
    if direction != "to-pc":
        hardware = {name: board[name] for name in ("fifo_overflow", "buffer_full", "frame_error")}
        ok = report("to board", sent, board, hardware, seconds) and ok
    return ok


def main():
    if len(sys.argv) not in (2, 3) or sys.argv[2:] not in ([], ["--damage"]):
        sys.exit(__doc__)
    damaged = "--damage" in sys.argv
    ok = True
    with serial.Serial(sys.argv[1], CONSOLE_BAUD, timeout=0.1) as port:
        reset(port)
        try:
            crc = int(wait_line(port, "READY", 10).split("=")[1], 16)
            if not crc == zlib.crc32(b"123456789") == CRC_CHECK:
                raise Failure(f"the CRC32 differs: board {crc:08x}")
            if kernel_counts(port) is None:
                print("Linux gives no counts for this port")
            for baud, direction, seconds in DAMAGE_PLAN if damaged else PLAN:
                passed = test(port, baud, direction, seconds, damaged)
                ok = ok and (passed or baud != TARGET_BAUD)
        except Failure as failure:
            print(f"FAILED: {failure}")
            ok = False
    print(f"RESULT: {'ok' if ok else 'failed'}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
