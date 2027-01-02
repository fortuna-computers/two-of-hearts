"""The try-out programs of our libraries: each says what it does, and ends with "all done"."""
import io
import socket
import wave
from pathlib import Path

from pc_link import Ended, LinkEnded
from pc_link.user_test import check, on_board, program_file, restarts, soon


def check_try_out(computer, name, *arguments):
    """Returns what it wrote."""
    path = f"/tmp/{name}.prog"
    computer.write_file(path, program_file(name))
    program = computer.start_program(path, *arguments, pipes=("output",))
    text = program.wait_output("all done\n", soon())
    end = program.wait(soon())
    check(end == Ended("finished", 0), f"{name} ends well: {end}")
    return text


@on_board
def test_res2h(computer):
    text = check_try_out(computer, "try-res2h")
    for line in ("cards = 2", "Two of Hearts", "The file has 33 bytes; it should be 33.", "3", "yes", "52", "gone"):
        check(line in text.splitlines(), f"{line!r} in what it wrote: {text}")


@on_board
def test_input(computer):
    computer.write_file("/tmp/try-input.prog", program_file("try-input"))
    program = computer.start_program("/tmp/try-input.prog", pipes=("output",))
    program.wait_output("Escape ends\n", soon())
    computer.type("aé")
    computer.move_mouse(412, 230)
    computer.click()
    computer.wheel(-1)
    text = program.wait_output("wheel down\n", soon())
    computer.press("ES")
    text += program.wait_output("all done\n", soon())
    end = program.wait(soon())
    check(end == Ended("finished", 0), f"try-input ends well: {end}")
    for line in ("key A pressed, types 'a'", "key É released, types 'é'", "mouse at 412 230", "button 1 pressed",
                 "button 1 released", "key Escape pressed"):
        check(line in text.splitlines(), f"{line!r} in what it wrote: {text}")


@on_board
def test_folders(computer):
    text = check_try_out(computer, "try-folders", "/")
    for line in ("/ has:", "  tmp  folder  0 bytes"):
        check(any(x.startswith(line) for x in text.splitlines()), f"{line!r} in what it wrote: {text}")


@on_board
def test_settings(computer):
    """Leaves the count as it starts: on the board it is on the user's card."""
    check_try_out(computer, "try-settings", "reset")
    for run in (1, 2):
        text = check_try_out(computer, "try-settings")
        check(f"This is run {run}." in text.splitlines(), f"run {run}: {text}")
    check_try_out(computer, "try-settings", "reset")


@on_board
def test_process(computer):
    text = check_try_out(computer, "try-process")
    for line in ("is paused", "goes on", "ended because it was stopped, with 0", "through the pipe: two of hearts"):
        check(line in text, f"{line!r} in what it wrote: {text}")


@on_board
def test_communication(computer):
    text = check_try_out(computer, "try-communication")
    for line in ("found by others in /proc/try-communication", "#########", "the first one heard from program"):
        check(line in text, f"{line!r} in what it wrote: {text}")
    for words in ("do you hear me?", "yes, I do", "look at the picture", "a heart"):
        check(f": {words}\n" in text, f"{words!r} was heard: {text}")


@on_board
def test_process_stopped_while_it_waits(computer):
    """As with Ctrl-C."""
    path = "/tmp/try-process.prog"
    computer.write_file(path, program_file("try-process"))
    program = computer.start_program(path, "wait", pipes=("output",))
    text = program.wait_output("ends this one\n", soon())
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("stopped", None), f"it ends by the stop: {end}, after {text}")


@on_board
def test_sound(computer):
    # Only its third part: all of it takes longer than the board's tests may wait.
    text = check_try_out(computer, "try-sound", "3")
    check(text.splitlines() == ["A scale on the piano.", "all done"], f"what it wrote: {text}")


def a_wav():
    """A tenth of a second of silence: mono, 16 bits, 8,000 Hz."""
    data = io.BytesIO()
    with wave.open(data, "wb") as out:
        out.setparams((1, 2, 8000, 0, "NONE", ""))
        out.writeframes(bytes(1600))
    return data.getvalue()


@on_board
def test_soundfiles(computer):
    sounds = Path(__file__).parent.parent / "sound-files"
    files = {"a.wav": a_wav(), "a.txt": b"just text\n"}
    for name in ("cbr_info.mp3", "cbr_stereo.mp3", "tone.mod", "tone.xm", "bach-prelude.mid"):
        files[name] = (sounds / name).read_bytes()
    paths = []
    for name, data in files.items():
        paths.append(f"/tmp/try-soundfiles-{name}")
        computer.write_file(paths[-1], data)
    lines = check_try_out(computer, "try-soundfiles", *paths).splitlines()
    said = dict(line.removeprefix("/tmp/try-soundfiles-").split(": ", 1) for line in lines if line != "all done")
    for name, start, end in (("a.wav", "WAV, 0.1 s", "8000 Hz, channels: 1"),
                             ("cbr_info.mp3", "MP3, 0.", "44100 Hz, channels: 2"),
                             ("cbr_stereo.mp3", "MP3, about 0.", "44100 Hz, channels: 2"),
                             ("tone.mod", "MOD, 1.9 s", "44100 Hz, channels: 2"),
                             ("tone.xm", "XM, about 1.9 s", "44100 Hz, channels: 2"),
                             ("bach-prelude.mid", "MIDI, ", "tracks: "),
                             ("a.txt", "", "")):
        text = said.get(name, "")
        check(text.startswith(start) and end in text, f"what it says of {name}: {lines}")
    check("," not in said["a.txt"], f"an error in words: {said['a.txt']}")
    for path in paths:
        computer.remove(path)
    # Without arguments, /rom/sounds, which only the tests' image has.
    if "sounds" in [entry.name for entry in computer.list("/rom")]:
        text = check_try_out(computer, "try-soundfiles")
        check("/rom/sounds/tone.mod: MOD, 1.9 s, 44100 Hz, channels: 2" in text.splitlines(), f"of /rom/sounds: {text}")


def free_port():
    with socket.socket() as one:
        one.bind(("", 0))
        return one.getsockname()[1]


@on_board
def test_network(computer):
    """The one that serves, and the one that gets a page, talk inside the computer: so it works on the board without a
    network too."""
    port = str(free_port())
    computer.write_file("/tmp/try-network-serve.prog", program_file("try-network"))
    server = computer.start_program("/tmp/try-network-serve.prog", "serve", port, "1", pipes=("output",))
    server.wait_output(f"serving port {port}\n", soon())
    text = check_try_out(computer, "try-network", "get", "127.0.0.1", port)
    check("HTTP/1.0 200 OK" in text and "You are 127.0.0.1." in text, f"the page: {text}")
    text = server.wait_output("all done\n", soon())
    check("127.0.0.1 asks, from port " in text, f"who asked: {text}")
    end = server.wait(soon())
    check(end == Ended("finished", 0), f"the server ends well: {end}")


@on_board
def test_give(computer):
    """Three visitors of a server on localhost, each given to a worker that was already running."""
    text = check_try_out(computer, "try-give", str(free_port()))
    for number in (1, 2, 3):
        line = f'visitor {number} got "the worker heard: hello {number}"'
        check(line in text.splitlines(), f"{line!r} in what it wrote: {text}")


@on_board
def test_wifi_list(computer):
    """Only the list: joining would take the computer out of its network. All of it takes 10 s, so it is stopped."""
    if "wifi" not in [entry.name for entry in computer.list("/net")]:
        return
    computer.write_file("/tmp/try-wifi.prog", program_file("try-wifi"))
    program = computer.start_program("/tmp/try-wifi.prog", pipes=("output",))
    program.wait_output(" networks:\n", soon())
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("stopped", None), f"it ends by the stop: {end}")


@on_board
def test_bluetooth_list(computer):
    """Only the lists: pairing needs a keyboard that waits for it. The search takes 15 s, so it is stopped."""
    if "bluetooth" not in [entry.name for entry in computer.list("/dev")]:
        return
    check_try_out(computer, "try-bluetooth", "paired")
    computer.write_file("/tmp/try-bluetooth.prog", program_file("try-bluetooth"))
    program = computer.start_program("/tmp/try-bluetooth.prog", pipes=("output",))
    program.wait_output(" near:\n", soon())
    program.ask_to_stop()
    end = program.wait(soon())
    check(end == Ended("stopped", None), f"it ends by the stop: {end}")


@on_board
def test_small(computer):
    text = check_try_out(computer, "try-small")
    check(len([x for x in text.splitlines() if " UTC, up for " in x]) == 5, f"5 times: {text}")
    computer.wait_log("try-small was here", soon())


@on_board
def test_threads(computer):
    lines = check_try_out(computer, "try-threads").splitlines()
    for name, until in (("fast", 10), ("middle", 5), ("slow", 2)):
        found = [x.strip() for x in lines if x.strip().startswith(name)]
        check(found == [f"{name}: {i}" for i in range(1, until + 1)], f"{name} counts to {until}: {lines}")
    check("The sum of all is 73; it should be 73." in lines, f"the sum: {lines}")


@on_board
@restarts
def test_restart(computer):
    computer.write_file("/tmp/try-small.prog", program_file("try-small"))
    computer.start_program("/tmp/try-small.prog", "restart")
    computer.wait_log("kernel: restarting", soon())
    try:
        computer.wait_log("a line that never comes", soon())
    except LinkEnded:  # which the board may only see as silence
        return
    check(False, "the computer didn't restart")
