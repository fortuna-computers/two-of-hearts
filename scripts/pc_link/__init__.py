"""The PC's side of the PC link: connects to an emulator or to the Nano, and makes requests to its kernel.

    from pc_link import Emulator

    with Emulator.join() as computer:
        print(computer.value("sound.volume").text)

Description: doc/internals/pc-tool.md
"""
from .computer import Computer, Emulator, Nano
from .link import Crashed, InUse, Link, LinkEnded, LinkError, OtherVersion, Refused, TimeLimit

__all__ = ["Computer", "Crashed", "Emulator", "InUse", "Link", "LinkEnded", "LinkError", "Nano",
           "OtherVersion", "Refused", "TimeLimit"]
