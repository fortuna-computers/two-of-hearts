"""Bluetooth: the settings change the radio, and are left as they were; the computer searches while somebody looks."""
import time

from pc_link import WRITE
from pc_link.user_test import check, on_board, soon


def wait_until(condition, text):
    end = time.monotonic() + soon()
    while not condition():
        check(time.monotonic() < end, text)
        time.sleep(0.05)


@on_board
def test_radio(computer):
    # On the Nano it comes with the C6, some 2 s after the start.
    wait_until(lambda: "bluetooth" in [entry.name for entry in computer.list("/dev")], "/dev/bluetooth appears")
    names = [entry.name for entry in computer.list("/dev/bluetooth")]
    check(names == ["first_keyboard", "nearby", "paired", "settings"], f"what is in it: {names}")
    with computer.open_database("/dev/bluetooth/settings", WRITE) as settings:
        before = settings["on"]
        try:
            for on in (not before, before):
                settings["on"] = on
                settings.flush()
                wait_until(lambda: computer.value("bluetooth.radio").text == ("on" if on else "off"),
                           f"the radio follows: {on}")
        finally:
            settings["on"] = before


@on_board
def test_search(computer):
    with computer.open_database("/dev/bluetooth/settings") as settings:
        if not settings["on"]:
            return  # as the user of this board wants it
    wait_until(lambda: computer.value("bluetooth.radio").text == "on", "the radio is on")
    with computer.open_database("/dev/bluetooth/nearby"):
        wait_until(lambda: computer.value("bluetooth.searching").text == "yes", "it searches")
    # Turning the radio off above also ended the search of a computer without a keyboard, such as the Nano.
    with computer.open_database("/dev/bluetooth/first_keyboard") as first:
        if first["state"] == "done":
            wait_until(lambda: computer.value("bluetooth.searching").text == "no", "the search ends")
