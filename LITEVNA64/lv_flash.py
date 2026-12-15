#!/usr/bin/env python3
"""Send a firmware file to a LiteVNA 64 through Zeenko's bootloader, from Windows, Linux or macOS.

The bytes on the wire are those of the open NanoVNA V2 project's bootload_firmware.py
(github.com/nanovna-v2/NanoVNA2-firmware), which needs a Unix tty; this one does not.
The bootloader itself (0x08000000-0x08003FFF) is never written: images start at 0x08004000.

    python lv_flash.py check --file firmware.bin
    python lv_flash.py --list
    python lv_flash.py info  --port COM12
    python lv_flash.py flash --port COM12 --file firmware.bin --dry-run
    python lv_flash.py flash --port COM12 --file firmware.bin

check says what a file is (build, kind, size, CRC32, SHA-256) and needs neither a unit nor
pyserial. flash says the same before it sends anything, and refuses the eraser and files it
does not know unless told otherwise. A file of a V0.2 build or later must have its SHA-256
beside it (compile.sh writes it), or --no-checksum must be given. info and flash open only a
port that shows the bootloader's USB id (04b4:0008), unless --force-port is given, and never
the ROM loader's. That id is the one every analyzer of the NanoVNA V2 family shows, in its
bootloader and in normal use: unplug any other analyzer first.
"""
from __future__ import annotations

import argparse
import hashlib
import logging
import os
import re
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import TYPE_CHECKING, Any

if TYPE_CHECKING:
    import serial                    # pyserial: loaded by load_serial() only when a port is used

log = logging.getLogger("lv_flash")

FLASH_START = 0x08004000
SETTINGS_START = 0x08050000          # DipStick and AetherVNA keep saved data from here up
BLOCK = 1200                         # bytes per acknowledged block, as in the V2 script
REG_NAMES = {0xF0: "device variant", 0xF1: "protocol version", 0xF2: "hardware revision",
             0xF3: "firmware major", 0xF4: "firmware minor"}

ROM_LOADER_VID_PID = "2e3c:df11"     # the processor's own ROM loader: nothing is ever sent to it
BOOTLOADER_VID_PID = "04b4:0008"     # Zeenko's bootloader as --list shows it (recorded from one unit). It is the NanoVNA V2
#                                      id: other units of that family show it too, so it does not prove a LiteVNA 64
FIRMWARE_VID_PID = "1209:0001"       # the unit running DipStick or AetherVNA: its console, not a port to send a file to
#                                      (a test id that other devices may use as well)

# The line the console's `version` command prints, as it lies inside every image: build and build id.
TAG = re.compile(rb"DipStick for LiteVNA 64 ([\w.+-]{1,11}) ([\w.+-]{1,40}) \(hardware layer: AetherVNA\)")
# Before V0.2 the same line carried a date and a time, and did not say what kind of image it was.
OLD_TAG = re.compile(rb"DipStick for LiteVNA 64 ([\w.+-]{1,11} \w{3} [ \d]\d \d{4} \d\d:\d\d:\d\d) \(hardware layer: AetherVNA\)")
# The last part of the build id is the kind of image.
KINDS = {"fw": "firmware", "guide": "firmware", "noguide": "firmware", "eraser": "eraser", "info": "info"}
# What the file holds outweighs what its tag says. The eraser's screen text and the info image's are in
# no firmware, and every image has the About line, which ends in the build.
ERASER_TEXT = b"Erasing saved data"
INFO_TEXT = b"Unit info"
ABOUT_LINE = b"LiteVNA 64 port "
# The six files made before V0.2, by SHA-256: (name, kind).
KNOWN_IMAGES = {
    "77785C1C7636ADC3A2F9D85DE6AF0EC90ADC7B451F8263057A4B06F8CA0785B9": ("DipStick V0.1, the released file", "firmware"),
    "FFB27DA3FADB70C530ACA757ABFEE6FA7FC3A081EA629D82C6ADA1D1FD6F805F": ("DipStick V0.1, a later local build (not the released file)", "firmware"),
    "53B2182AD31321877884E56DE6DAF8149F31EF56BC465609169FE7CB704C22B7": ("DipStick V0.1-2g4, V0.1 with the 2.4 GHz band", "firmware"),
    "81DEB23AA9176A02CD358C2D565635FDD7D713810EF9C2A58DF52C669DABB63E": ("DipStick V0.1, the edge-fix test build", "firmware"),
    "BF06BC589E6486D85BAFF122B5282F83B05D9D7A2C35510C14B635486052AAD9": ("Info, built from V0.1", "info"),
    "7A942C20E234587ECD573C7B26DB91D0A98F43FFA6EFEFE5673EBA6A3BA2E73A": ("Eraser, built from V0.1", "eraser"),
}
SUM_LINE = re.compile(r"([0-9A-Fa-f]{64})(?:[ \t]+\*?(.*\S))?[ \t]*")


@dataclass(frozen=True)
class ImageFacts:
    """What a firmware file is, worked out from its bytes alone."""
    tag: str                         # build and build id as found in the file, "" when there is none
    tagged: bool                     # the tag is of the V0.2 form, which the unit can show
    name: str                        # for one of the files made before V0.2, else ""
    kind: str                        # firmware, eraser, info or unknown
    size: int
    crc32: str                       # hex in upper case, as the unit shows it
    sha256: str
    doubt: str = ""                  # why the tag was not believed, "" when it was


def only_match(pattern: re.Pattern[bytes], image: bytes) -> re.Match[bytes] | None:
    """The match when the pattern is in the file exactly once."""
    matches = list(pattern.finditer(image))
    return matches[0] if len(matches) == 1 else None


def content_kind(image: bytes) -> str:
    """The kind of image that the screen text inside it gives away."""
    if ERASER_TEXT in image:
        return "eraser"
    return "info" if INFO_TEXT in image else "firmware"


def tagged_kind(image: bytes, build: str, build_id: str) -> tuple[str, str]:
    """The kind of a V0.2 image and, when its tag was not believed, why. A tag alone never makes a firmware."""
    said, held = KINDS.get(build_id.rsplit("-", 1)[-1], "unknown"), content_kind(image)
    if held == "eraser":
        return "eraser", "" if said == "eraser" else "the tag does not say eraser, but the file holds the eraser's screen text"
    if said == "unknown":
        return "unknown", "the build id does not end in a kind of image"
    if held != said:
        return "unknown", f"the tag says {said}, but what the file holds is that of {held}"
    if ABOUT_LINE + build.encode() + b"\0" not in image:
        return "unknown", f"the tag says build {build}, but the About line inside the file does not"
    return said, ""


def identify_image(image: bytes) -> ImageFacts:
    sha256 = hashlib.sha256(image).hexdigest().upper()
    crc32 = f"{zlib.crc32(image):08X}"
    new, old = only_match(TAG, image), only_match(OLD_TAG, image)
    tag, tagged, name, kind, doubt = "", False, "", "unknown", ""
    if new:
        build, build_id = new.group(1).decode(), new.group(2).decode()
        tag, tagged = f"{build} {build_id}", True
        kind, doubt = tagged_kind(image, build, build_id)
    elif sha256 in KNOWN_IMAGES:
        name, kind = KNOWN_IMAGES[sha256]
    elif ERASER_TEXT in image:
        kind = "eraser"
    if old and not tagged:
        tag = old.group(1).decode()
    return ImageFacts(tag, tagged, name, kind, len(image), crc32, sha256, doubt)


def build_warnings(facts: ImageFacts) -> list[str]:
    """A build that cannot be traced to a commit is no evidence of anything."""
    if not facts.tagged:
        return []
    marks = facts.tag.split(" ", 1)[1].split("-")
    warnings = []
    if "dirty" in marks:
        warnings.append("built from sources with changes that are not committed (dirty)")
    if "nogit" in marks:
        warnings.append("built without git, so the sources cannot be traced (nogit)")
    return warnings


def report_image(path: Path, facts: ImageFacts) -> None:
    log.info("file     %s", path.name)
    if facts.name:
        log.info("known as %s", facts.name)
    if facts.tagged:
        log.info("tag      %s", facts.tag)
    elif facts.tag:
        log.info("tag      %s (from before V0.2: it does not say which build or what kind)", facts.tag)
    else:
        log.info("tag      none")
    log.info("kind     %s", facts.kind)
    log.info("size     %d bytes", facts.size)
    log.info("CRC32    %s", facts.crc32)
    log.info("SHA-256  %s", facts.sha256)
    if facts.doubt:
        log.warning("warning: %s", facts.doubt)
    for warning in build_warnings(facts):
        log.warning("warning: %s", warning)


def read_sums(path: Path) -> list[tuple[str, str]]:
    """The (file name, SHA-256) pairs of a checksum file; the name is "" when a line holds a hash alone."""
    sums = []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not line.strip():
            continue
        match = SUM_LINE.fullmatch(line.strip())
        if match is None:
            raise ValueError(f"{path.name}: not a line of a SHA-256 file: {line.strip()[:40]!r}")
        name = (match.group(2) or "").replace("\\", "/").rsplit("/", 1)[-1]
        sums.append((name, match.group(1).upper()))
    return sums


def same_file_name(one: str, other: str) -> bool:
    """Whether two names are one file in a folder: letter case does not count where the system ignores it."""
    return os.path.normcase(one) == os.path.normcase(other)


def expected_sums(path: Path) -> list[tuple[str, str]]:
    """What the checksum files beside an image say its SHA-256 must be: (checksum file, hash)."""
    expected = []
    own = path.with_name(path.name + ".sha256")
    if own.is_file():
        sums = read_sums(own)
        mine = [value for name, value in sums if same_file_name(name, path.name)]
        if not mine and len(sums) == 1:
            mine = [sums[0][1]]
        if not mine:
            raise ValueError(f"{own.name} lies beside the file but holds no SHA-256 for it")
        expected += [(own.name, value) for value in mine]
    shared = path.with_name("SHA256SUMS.txt")
    if shared.is_file():
        mine = [value for name, value in read_sums(shared) if same_file_name(name, path.name)]
        if not mine:
            log.info("checksum %s beside the file does not list it", shared.name)
        expected += [(shared.name, value) for value in mine]
    return expected


def verify_sums(path: Path, facts: ImageFacts, no_checksum: bool) -> None:
    """Refuse a file whose SHA-256 is not the one written down beside it, and a V0.2 file with none beside it.

    Nothing inside an image says how long it must be, so a file cut short after its tag looks like a whole one.
    """
    expected = expected_sums(path)
    for source, value in expected:
        if value != facts.sha256:
            raise ValueError(f"the SHA-256 does not match {source}, which says {value}: "
                             "the file is damaged or is not the one that was built")
        log.info("checksum matches %s", source)
    if facts.tagged and not expected:
        if not no_checksum:
            raise ValueError(f"no checksum beside the file, so nothing says the file is whole. Nothing sent. Put "
                             f"{path.name}.sha256 (compile.sh writes it) beside the file, or add --no-checksum "
                             "if you are sure the file is whole")
        log.warning("warning: no checksum beside the file (compile.sh writes %s.sha256), "
                    "so nothing here says the file is whole", path.name)


def read_identity(port: serial.Serial) -> dict[int, int]:
    """Read registers 0xf0-0xf4. Changes nothing on the unit."""
    port.write(bytes(8))             # reset the protocol to a known state
    port.reset_input_buffer()
    port.write(b"".join(bytes([0x10, reg]) for reg in REG_NAMES))
    reply = port.read(len(REG_NAMES))
    if len(reply) != len(REG_NAMES):
        raise TimeoutError(f"the unit answered {len(reply)} of {len(REG_NAMES)} bytes")
    return dict(zip(REG_NAMES, reply))


def in_bootloader(identity: dict[int, int]) -> bool:
    return identity[0xF3] == 0xFF    # firmware major reads 0xff only in the bootloader


def block_command(data: bytes) -> bytes:
    """One block as FIFO writes of up to 255 bytes, then an 'indicate' the bootloader answers when done."""
    parts: list[bytes] = []
    for i in range(0, len(data), 255):
        chunk = data[i:i + 255]
        parts += [b"\x28\xe4", bytes([len(chunk)]), chunk]
    parts.append(b"\x0d")
    return b"".join(parts)


def check_image(image: bytes) -> None:
    """Refuse a file that does not look like a program for 0x08004000."""
    if len(image) < 1024 or len(image) > SETTINGS_START - FLASH_START:
        raise ValueError(f"{len(image)} bytes is not a plausible firmware size")
    stack = int.from_bytes(image[0:4], "little")
    entry = int.from_bytes(image[4:8], "little")
    if not 0x20000000 < stack <= 0x20038000:
        raise ValueError(f"first word 0x{stack:08x} is not a RAM address: not a firmware image for this chip")
    if not FLASH_START <= entry < FLASH_START + len(image) or not entry & 1:
        raise ValueError(f"start address 0x{entry:08x} is outside the file: not built for 0x{FLASH_START:08x}")
    log.info("image: %d bytes, stack 0x%08x, start 0x%08x", len(image), stack, entry)


def examine(path: Path, no_checksum: bool = False) -> tuple[bytes, ImageFacts]:
    """Read a file, say what it is, and stop if its checksum or its shape is wrong. Needs no unit."""
    image = path.read_bytes()
    facts = identify_image(image)
    report_image(path, facts)
    verify_sums(path, facts, no_checksum)
    check_image(image)
    if facts.tagged and facts.kind == "firmware":
        build, build_id = facts.tag.split(" ", 1)
        log.info("after the restart Settings > About must show: LiteVNA 64 port %s, and under it: build %s", build, build_id)
    return image, facts


def check(path: Path, no_checksum: bool = False) -> bool:
    """The offline action: true only for a DipStick firmware this script can name."""
    _, facts = examine(path, no_checksum)
    if facts.kind == "firmware":
        log.info("check passed: a DipStick firmware")
        return True
    reason = {"eraser": "this is the eraser, which clears every saved calibration and setting",
              "info": "this is the info image, which shows facts about the unit and is not a DipStick",
              "unknown": "not an image this script knows"}[facts.kind]
    log.error("check failed: %s", reason)
    return False


def refuse_unwanted(facts: ImageFacts, allow_eraser: bool, allow_unknown: bool) -> None:
    """The eraser and files of unknown kind are sent only when asked for by name."""
    if facts.kind == "eraser":
        if not allow_eraser:
            raise ValueError("this is the eraser: it clears every saved calibration and every setting on the unit. "
                             "Nothing sent. To send it all the same, add --allow-eraser")
        log.warning("warning: sending the eraser: it clears every saved calibration and every setting")
    elif facts.kind == "unknown":
        if not allow_unknown:
            raise ValueError("this is not an image this script knows (stock firmware is one such). "
                             "Nothing sent. To send it all the same, add --allow-unknown")
        log.warning("warning: sending a file of unknown kind")
    elif facts.kind == "info":
        log.info("this is the info image, not a DipStick: it writes nothing, shows facts about the unit and stops")


def load_serial() -> Any:
    """pyserial, imported only when a port is really used."""
    try:
        import serial
        import serial.tools.list_ports
    except ImportError as error:
        raise RuntimeError("this needs pyserial: python -m pip install pyserial") from error
    return serial


def vid_pid_text(vid: int | None, pid: int | None) -> str:
    return f"{vid:04x}:{pid:04x}" if vid is not None and pid is not None else ""


def port_key(device: str) -> str:
    """One spelling for a port name, so that COM12, com12, //./COM12 and a /dev link to the same port compare equal."""
    device = device.strip()
    if os.name == "nt":
        return device.upper().replace("/", "\\").removeprefix("\\\\.\\")
    return os.path.realpath(device)


def list_ports(serial_module: Any) -> None:
    """Print every serial port the system lists. Opens none of them."""
    ports = sorted(serial_module.tools.list_ports.comports(), key=lambda info: info.device)
    if not ports:
        log.info("no serial ports")
    for info in ports:
        log.info("%-14s %-9s  %s", info.device, vid_pid_text(info.vid, info.pid) or "-", info.description)


def find_port(serial_module: Any, device: str) -> Any:
    """The system's entry for a port. A port that is not in its list cannot be told from the ROM loader. Opens nothing."""
    for info in serial_module.tools.list_ports.comports():
        if port_key(info.device) == port_key(device):
            return info
    raise RuntimeError(f"port {device.strip()} is not in the system's list of serial ports, so what it is cannot be "
                       "looked up. Nothing sent. --list shows the ports and their names")


def check_port(device: str, vid_pid: str, force: bool) -> None:
    """Say which USB device a port is, and refuse the ones that must not be written to."""
    vid_pid = vid_pid.lower()
    log.info("port %s: VID:PID %s", device, vid_pid or "not known (the system lists it, but not as a USB port)")
    if vid_pid == ROM_LOADER_VID_PID.lower():
        raise RuntimeError(f"{vid_pid} is the processor's own ROM loader, not Zeenko's bootloader: nothing is sent to it. "
                           "Switch off, unplug USB, switch on")
    if vid_pid != BOOTLOADER_VID_PID.lower():
        if vid_pid == FIRMWARE_VID_PID.lower() and not force:
            raise RuntimeError(f"{vid_pid} is the id of a unit running DipStick or AetherVNA, not of the bootloader "
                               f"({BOOTLOADER_VID_PID.lower()}). Nothing sent. Switch off, then on with the jog pushed "
                               "straight in")
        if not force:
            raise RuntimeError(f"the bootloader is {BOOTLOADER_VID_PID.lower()} and this port is not. Nothing sent. "
                               "To use it all the same, add --force-port")
        log.warning("warning: using a port that is not the bootloader's %s", BOOTLOADER_VID_PID.lower())
    else:
        log.info("that is the id of a NanoVNA V2 family bootloader, which the LiteVNA 64's is: "
                 "make sure no other analyzer is plugged in")


def open_port(device: str, force: bool) -> serial.Serial:
    """Open a port under the name the system lists it by, after looking at what it is."""
    serial_module = load_serial()
    info = find_port(serial_module, device)
    check_port(info.device, vid_pid_text(info.vid, info.pid), force)
    return serial_module.Serial(info.device, timeout=5, write_timeout=5)


def flash(port: serial.Serial, image: bytes, dry_run: bool) -> None:
    identity = read_identity(port)
    for reg, value in identity.items():
        log.info("%-17s 0x%02x", REG_NAMES[reg], value)
    if not in_bootloader(identity):
        raise RuntimeError("the unit is running its firmware, not the bootloader: switch it on with the jog pushed straight in")
    if dry_run:
        log.info("dry run: a bootloader answered (it was asked what it is, nothing else was sent); "
                 "%d bytes would be written at 0x%08x; nothing written", len(image), FLASH_START)
        return
    port.write(b"\x22\xe0" + FLASH_START.to_bytes(4, "little"))
    for offset in range(0, len(image), BLOCK):
        port.write(block_command(image[offset:offset + BLOCK]))
        if len(port.read(1)) != 1:
            raise TimeoutError(f"no answer after the block at offset {offset}: the image is incomplete, "
                               "leave the unit in the bootloader and send a file again")
        log.info("written %d / %d", min(offset + BLOCK, len(image)), len(image))
    log.info("all of it is written. The unit restarts now: keep your hands off the jog until the menu shows")
    port.write(bytes([0x20, 0xEF, 0x5E]))    # restart into the new firmware
    log.info("done: the unit is restarting")


def main() -> int:
    # No shortened options: --force must not be taken for --force-port
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                                     allow_abbrev=False)
    parser.add_argument("action", nargs="?", choices=["check", "info", "flash"])
    parser.add_argument("--list", action="store_true", help="list the serial ports with VID:PID and description, and stop")
    parser.add_argument("--port", help="serial port, e.g. COM12 or /dev/ttyACM0 (info, flash)")
    parser.add_argument("--file", type=Path, help="firmware .bin (check, flash)")
    parser.add_argument("--dry-run", action="store_true",
                        help="check the file and, when --port is given, the unit; send nothing")
    parser.add_argument("--allow-eraser", action="store_true",
                        help="send the eraser, which clears every saved calibration and setting")
    parser.add_argument("--allow-unknown", action="store_true",
                        help="send a file this script cannot name, stock firmware for one")
    parser.add_argument("--no-checksum", action="store_true",
                        help="take a V0.2 file that has no .sha256 beside it, though nothing then says it is whole")
    parser.add_argument("--force-port", action="store_true",
                        help="use a port whose VID:PID is not the bootloader's (never the ROM loader's)")
    args = parser.parse_args()
    if args.action is None and not args.list:
        parser.error("give an action (check, info, flash) or --list")
    if args.action in ("check", "flash") and args.file is None and not args.list:
        parser.error(f"{args.action} needs --file")
    if not args.list and args.port is None and (args.action == "info" or (args.action == "flash" and not args.dry_run)):
        parser.error(f"{args.action} needs --port")
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    try:
        if args.list:
            list_ports(load_serial())
        elif args.action == "check":
            return 0 if check(args.file, args.no_checksum) else 1
        elif args.action == "info":
            with open_port(args.port, args.force_port) as port:
                identity = read_identity(port)
                for reg, value in identity.items():
                    log.info("%-17s 0x%02x", REG_NAMES[reg], value)
                log.info("mode: %s", "bootloader" if in_bootloader(identity) else "firmware running")
        else:
            image, facts = examine(args.file, args.no_checksum)
            refuse_unwanted(facts, args.allow_eraser, args.allow_unknown)
            if args.port is None:
                log.info("dry run: the file can be sent; no --port given, so no unit was looked at; nothing sent")
                return 0
            with open_port(args.port, args.force_port) as port:
                flash(port, image, args.dry_run)
    except (OSError, ValueError, RuntimeError, TimeoutError) as error:
        log.error("error: %s", error)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
