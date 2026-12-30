"""Links one of the kernel's tests for the board, at the address that the kernel gave it.
Description: doc/internals/nano.md "Tests"."""
import os
import pathlib
import shutil
import struct
import subprocess

from .library import ROOT
from .link import LinkError

KERNEL = ROOT / "build/nano/os/two-of-hearts.elf"
OBJECTS = ROOT / "build/nano/test-objects"
LINKED = OBJECTS / "linked"
SCRIPT = ROOT / "test/nano/test.ld"
# With what the kernel doesn't use of them, so doesn't have.
LIBRARIES = [*(ROOT / f"build/nano/os/esp-idf/{name}/lib{name}.a"
               for name in ("esp_driver_gptimer", "esp_hal_timg", "esp_driver_gpio")), "-lm", "-lc", "-lgcc"]
ANYWHERE = 0x48800000  # only to know the size, which is the same at any address


def find_tool(name):
    """From ESP-IDF, which may not be loaded in this shell. None without it."""
    name = f"riscv32-esp-elf-{name}"
    tools = pathlib.Path(os.environ.get("IDF_TOOLS_PATH") or "~/.espressif").expanduser()
    installed = sorted(tools.glob(f"tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/{name}"))
    return shutil.which(name) or (str(installed[-1]) if installed else None)


def _symbol(elf, name):
    """The value of a symbol, from a 32-bit ELF file."""
    data = elf.read_bytes()
    table, entry_size, count = struct.unpack_from("<I", data, 32)[0], *struct.unpack_from("<HH", data, 46)
    sections = [struct.unpack_from("<10I", data, table + i * entry_size) for i in range(count)]
    for _, kind, _, _, at, size, link, *_ in sections:
        if kind != 2:  # SHT_SYMTAB
            continue
        names = sections[link][4]
        for where in range(at, at + size, 16):
            text, value = struct.unpack_from("<II", data, where)
            if data.startswith(name.encode() + b"\0", names + text):
                return value
    raise LinkError(f"{elf} has no {name}")


def link(file, address=ANYWHERE):
    """file: the test's source, such as test/platform/lock.c. Returns what goes to the kernel, the size that it needs
    in memory, and the linked file, for the functions' names."""
    compiler = find_tool("gcc")
    if not compiler:
        raise LinkError("linking a test needs ESP-IDF's compiler")
    test = (OBJECTS / file).with_suffix(".o")
    if not test.exists():
        raise LinkError(f"{test} doesn't exist: run make nano-tests first")
    linked = (LINKED / file).with_suffix(".elf")
    linked.parent.mkdir(parents=True, exist_ok=True)
    done = subprocess.run(
        [compiler, "-march=rv32imafc_zicsr_zifencei", "-mabi=ilp32f", "-static", "-nostartfiles", "-nodefaultlibs",
         "-Wl,--no-relax", "-Wl,--gc-sections", "-Wl,--no-warn-rwx-segments", f"-Wl,--just-symbols={KERNEL}",
         f"-Wl,--defsym=TEST_ADDRESS={address:#x}", "-T", SCRIPT, "-o", linked, test, *LIBRARIES],
        capture_output=True, text=True)
    if done.returncode != 0:
        raise LinkError(f"cannot link {file}:\n{done.stderr}")
    binary = linked.with_suffix(".bin")
    subprocess.run([find_tool("objcopy"), "-O", "binary", linked, binary], check=True)
    return binary.read_bytes(), _symbol(linked, "test_end_address") - address, linked
