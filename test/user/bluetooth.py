"""Bluetooth: the settings are there and change the radio, and are left as they were."""
import time

from pc_link import WRITE
from pc_link.user_test import check, soon


def wait_until(condition, text):
    end = time.monotonic() + soon()
    while not condition():
        check(time.monotonic() < end, text)
        time.sleep(0.05)


def test_radio(computer):
    # On the Nano it comes with the C6, some 2 s after the start.
    wait_until(lambda: "bluetooth" in [entry.name for entry in computer.list("/dev")], "/dev/bluetooth appears")
    names = [entry.name for entry in computer.list("/dev/bluetooth")]
    check(names == ["paired", "settings"], f"what is in it: {names}")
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
