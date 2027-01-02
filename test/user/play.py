"""The program play, on both: real files of each format, and its messages. What is heard: test/kernel/play.c."""
import time
from pathlib import Path

from pc_link import Ended
from pc_link.user_test import check, on_board, soon

SOUNDS = Path(__file__).parent.parent / "sound-files"


def start(computer, *arguments):
    return computer.start_program("/rom/bin/play", *arguments, pipes=("output", "error"))


def read_all(stream):
    data = b""
    while (piece := stream.read(seconds=soon())) is not None:
        data += piece
    return data.decode()


def check_end(program, result, error):
    end = program.wait(soon())
    said = read_all(program.error)
    check(end == Ended("finished", result), f"it ends with {result}: {end}, {said}")
    check(said == error, f"what it wrote in error: {said!r}, not {error!r}")


@on_board
def test_formats(computer):
    """Whole those of half a second, and the long ones until "stop"."""
    short = {"cbr_info.mp3": "44100 Hz, MP3 128 kbps, stereo, 0:00", "tone.mod": "MOD, 4 channels, 0:01"}
    long = {"happy-adventure.mp3": "44100 Hz, MP3 ", "heatwave-cruise.mod": "MOD, 4 channels, 1:",
            "my-street.xm": "XM, 8 channels, 3:", "bach-prelude.mid": "MIDI, "}
    for name in (*short, *long):
        computer.write_file(f"/tmp/{name}", (SOUNDS / name).read_bytes())
    program = start(computer, *(f"/tmp/{name}" for name in short))
    check_end(program, 0, "")
    text = read_all(program.output)
    check(text == "".join(f"/tmp/{name}: {about}\n" for name, about in short.items()), f"what it wrote: {text}")
    for name, about in long.items():
        program = start(computer, f"/tmp/{name}")
        program.wait_output(f"/tmp/{name}: {about}", soon())
        time.sleep(1)
        program.ask_to_stop()
        check_end(program, 0, "")
    for name in (*short, *long):
        computer.remove(f"/tmp/{name}")


@on_board
def test_not_sound(computer):
    computer.write_file("/tmp/play.txt", b"just text\n")
    program = start(computer, "/tmp/play.txt", "/tmp/play-none.wav")
    check_end(program, 1, "play: /tmp/play.txt: this sound format isn't supported\n"
                          "play: /tmp/play-none.wav: no such file or folder\n")
    computer.remove("/tmp/play.txt")


@on_board
def test_no_arguments(computer):
    check_end(start(computer), 2, "usage: play [-q] FILE...\n")
