"""The Nano's serial port. The only module here that needs pyserial."""
import fcntl
import os
import struct
import termios
import time

import serial

BAUD = 3000000


class QuietSerial(serial.Serial):
    """Opens the port without a reset. DTR and RTS are wired to the reset and to BOOT: one alone
    does something, and Linux turns both on when it opens the port. So both go off at once."""

    def _update_dtr_state(self):
        if self.is_open:
            super()._update_dtr_state()
        else:
            lines = struct.pack("I", termios.TIOCM_DTR | termios.TIOCM_RTS)
            fcntl.ioctl(self.fd, termios.TIOCMBIC, lines)

    def _update_rts_state(self):
        if self.is_open:
            super()._update_rts_state()


class Cable:
    """The line to the board."""

    def __init__(self, path):
        """Raises OSError if it isn't there."""
        self.user_lock = None  # freed with the line, as in an emulator's
        self._port = QuietSerial(path, BAUD)

    def reset(self):
        """Restarts the board. Before anything is read, or half a line may stay."""
        self._port.dtr = False
        self._port.rts = True
        time.sleep(0.1)
        self._port.reset_input_buffer()
        self._port.rts = False

    def fileno(self):
        return self._port.fileno()

    def read(self, size):
        return os.read(self._port.fileno(), size)

    def write(self, data):
        self._port.write(data)

    def close(self):
        self._port.close()
        if self.user_lock:
            self.user_lock.free()
