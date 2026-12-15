#!/usr/bin/env python3
"""Check what LITEVNA64/lv_flash.py says about a file and what it refuses, without a unit.

Made-up images go through `check` and `flash --dry-run`; a stand-in for pyserial records
what would have been opened and sent; and LITEVNA64/compile.sh is asked for build ids it
must refuse, which it does before it compiles anything. Needs Python 3.9 or later and
nothing else (a POSIX sh for the compile.sh part, which is skipped without one). From
anywhere:

    python tools/check_lv_flash.py
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
LV_FLASH = REPO / "LITEVNA64" / "lv_flash.py"
ON_WINDOWS = os.name == "nt"
BOOT_PORT = "COM91" if ON_WINDOWS else "/dev/ttyACM91"     # stands for Zeenko's bootloader
ROM_PORT = "COM92" if ON_WINDOWS else "/dev/ttyACM92"      # stands for the processor's ROM loader
PLAIN_PORT = "COM93" if ON_WINDOWS else "/dev/ttyS93"      # a port that is not a USB device
RUNNING_PORT = "COM94" if ON_WINDOWS else "/dev/ttyACM94"  # stands for the unit running its firmware
OTHER_PORT = "COM95" if ON_WINDOWS else "/dev/ttyACM95"    # some other USB serial device
PORTS = [[BOOT_PORT, 0x04B4, 0x0008, "stand-in bootloader"],
         [ROM_PORT, 0x2E3C, 0xDF11, "stand-in ROM loader"],
         [PLAIN_PORT, None, None, "stand-in plain port"],
         [RUNNING_PORT, 0x1209, 0x0001, "stand-in running firmware"],
         [OTHER_PORT, 0x1A86, 0x55D3, "stand-in other device"]]
IN_BOOTLOADER = "020140ff00"         # registers 0xf0-0xf4; firmware major 0xff means bootloader
FIRMWARE_RUNNING = "0201400102"
ASK_IDENTITY = bytes(8) + bytes.fromhex("10f010f110f210f310f4")

ERASER_TEXT = b"Erasing saved data"
INFO_TEXT = b"Unit info"

FAKE_SERIAL = '''
import os


class Serial:
    def __init__(self, device, timeout=None, write_timeout=None):
        self.note(f"open {device}")

    def __enter__(self):
        return self

    def __exit__(self, *reason):
        return False

    def note(self, text):
        with open(os.environ["LV_FAKE_LOG"], "a", encoding="ascii") as log:
            log.write(text + "\\n")

    def write(self, data):
        self.note("write " + bytes(data).hex())

    def reset_input_buffer(self):
        pass

    def read(self, count):
        return bytes.fromhex(os.environ["LV_FAKE_IDENTITY"]) if count == 5 else b"Z"
'''
FAKE_LIST_PORTS = '''
import json
import os


class Port:
    def __init__(self, device, vid, pid, description):
        self.device, self.vid, self.pid, self.description = device, vid, pid, description


def comports():
    return [Port(*row) for row in json.loads(os.environ["LV_FAKE_PORTS"])]
'''


def make_image(tag: str = "", about: str = "", *texts: bytes, size: int = 4096) -> bytes:
    """A file with a start like a program for 0x08004000 and the given strings inside it."""
    parts = [(0x20018000).to_bytes(4, "little"), (0x08004101).to_bytes(4, "little"), bytes(range(1, 250))]
    if tag:
        parts.append(f"DipStick for LiteVNA 64 {tag} (hardware layer: AetherVNA)\r\n".encode() + b"\0")
    if about:
        parts.append(b"DT-1.16 \x80 LiteVNA 64 port " + about.encode() + b"\0")
    parts += [text + b"\0" for text in texts]
    body = b"".join(parts)
    return body + bytes(index % 251 for index in range(size - len(body)))


def firmware_image(build_id: str = "0A1B2C3-fw") -> bytes:
    return make_image(f"V0.2-t {build_id}", "V0.2-t")


def wire_bytes(image: bytes) -> bytes:
    """What the NanoVNA V2 update protocol sends for an image, written out a second time here."""
    sent = ASK_IDENTITY + bytes.fromhex("22e000400008")
    for start in range(0, len(image), 1200):
        block = image[start:start + 1200]
        for at in range(0, len(block), 255):
            chunk = block[at:at + 255]
            sent += b"\x28\xe4" + bytes([len(chunk)]) + chunk
        sent += b"\x0d"
    return sent + b"\x20\xef\x5e"


class FlasherCase(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.log = self.folder / "port.log"

    def put(self, image: bytes, name: str = "image.bin", with_sum: bool = True) -> Path:
        """Write an image and, as compile.sh does, its SHA-256 beside it."""
        path = self.folder / name
        path.write_bytes(image)
        if with_sum:
            self.put_sum(path)
        else:
            path.with_name(path.name + ".sha256").unlink(missing_ok=True)
        return path

    def put_sum(self, path: Path, digest: str | None = None, listed_as: str | None = None, shared: bool = False) -> None:
        digest = digest or hashlib.sha256(path.read_bytes()).hexdigest()
        target = path.with_name("SHA256SUMS.txt") if shared else path.with_name(path.name + ".sha256")
        target.write_text(f"{digest} *{listed_as or path.name}\n", encoding="ascii")

    def stand_in(self, module_text: str, list_ports_text: str = "") -> Path:
        """A folder holding a package named serial, to go on the path in place of pyserial."""
        root = self.folder / "modules"
        (root / "serial" / "tools").mkdir(parents=True)
        (root / "serial" / "__init__.py").write_text(module_text, encoding="ascii")
        (root / "serial" / "tools" / "__init__.py").write_text("", encoding="ascii")
        (root / "serial" / "tools" / "list_ports.py").write_text(list_ports_text, encoding="ascii")
        return root

    def run_flasher(self, *args: str | Path, modules: Path | None = None, identity: str = IN_BOOTLOADER) -> tuple[int, str]:
        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", LV_FAKE_LOG=str(self.log),
                   LV_FAKE_PORTS=json.dumps(PORTS), LV_FAKE_IDENTITY=identity)
        if modules is not None:
            env["PYTHONPATH"] = str(modules)
        done = subprocess.run([sys.executable, str(LV_FLASH), *map(str, args)], env=env, capture_output=True,
                              text=True, timeout=60, check=False)
        return done.returncode, done.stdout + done.stderr

    def port_log(self) -> list[str]:
        return self.log.read_text(encoding="ascii").splitlines() if self.log.exists() else []

    def sent(self) -> bytes:
        return b"".join(bytes.fromhex(line.split()[1]) for line in self.port_log() if line.startswith("write "))

    def assert_kind(self, image: bytes, kind: str, passes: bool = False) -> str:
        """`check` names the kind and passes only a firmware; returns what it printed."""
        code, said = self.run_flasher("check", "--file", self.put(image))
        self.assertIn(f"kind     {kind}\n", said)
        self.assertEqual(code, 0 if passes else 1, said)
        return said

    def assert_dry_run(self, image: bytes, sends: bool, *flags: str) -> str:
        code, said = self.run_flasher("flash", "--dry-run", "--file", self.put(image), *flags)
        self.assertEqual(code, 0 if sends else 1, said)
        self.assertEqual("the file can be sent" in said, sends, said)
        return said


class Identity(FlasherCase):
    def test_firmware_with_its_checksum_passes(self) -> None:
        image = firmware_image()
        said = self.assert_kind(image, "firmware", passes=True)
        self.assertIn("tag      V0.2-t 0A1B2C3-fw\n", said)
        self.assertIn(f"size     {len(image)} bytes\n", said)
        self.assertIn(f"CRC32    {zlib.crc32(image):08X}\n", said)
        self.assertIn(f"SHA-256  {hashlib.sha256(image).hexdigest().upper()}\n", said)
        # What the unit's About screen shows of a build (dt_screens.c, build_about): no screen that is not there
        self.assertIn("after the restart Settings > About must show: LiteVNA 64 port V0.2-t, and under it: build 0A1B2C3-fw\n", said)
        self.assertNotIn("Unit check", said)
        self.assertIn("checksum matches image.bin.sha256", said)
        self.assertNotIn("warning", said)
        self.assert_dry_run(image, True)

    def test_a_new_image_with_no_checksum_beside_it_is_refused(self) -> None:
        """Nothing in an image says how long it must be: a file cut short after its tag looks whole."""
        whole = firmware_image()
        for image in (whole, whole[:2048]):
            with self.subTest(size=len(image)):
                path = self.put(image, with_sum=False)
                for args in (["check"], ["flash", "--dry-run"]):
                    code, said = self.run_flasher(*args, "--file", path)
                    self.assertEqual(code, 1, said)
                    self.assertIn("kind     firmware\n", said)
                    self.assertIn("error: no checksum beside the file", said)
                    self.assertIn("--no-checksum", said)
                    self.assertNotIn("check passed", said)
                    self.assertNotIn("the file can be sent", said)
                    code, said = self.run_flasher(*args, "--no-checksum", "--file", path)
                    self.assertEqual(code, 0, said)
                    self.assertIn("warning: no checksum beside the file", said)
        # The half file beside the checksum of the whole one, as a download cut short would lie
        path = self.put(whole[:2048], with_sum=False)
        self.put_sum(path, hashlib.sha256(whole).hexdigest())
        for flags in ([], ["--no-checksum"]):
            code, said = self.run_flasher("check", *flags, "--file", path)
            self.assertEqual(code, 1, said)
            self.assertIn("the SHA-256 does not match", said)

    def test_a_file_from_before_v02_needs_no_checksum(self) -> None:
        path = self.put(make_image("V0.1 Dec 12 2026 09:32:12", "V0.1"), with_sum=False)
        code, said = self.run_flasher("flash", "--dry-run", "--allow-unknown", "--file", path)
        self.assertEqual(code, 0, said)
        self.assertNotIn("checksum", said)

    def test_options_are_not_shortened(self) -> None:
        """--force must not be taken for --force-port, nor --allow for one of the two."""
        path = self.put(firmware_image())
        for short in ("--force", "--allow-e", "--no-check", "--dry"):
            with self.subTest(option=short):
                code, said = self.run_flasher("flash", "--dry-run", "--file", path, short)
                self.assertEqual(code, 2, said)
                self.assertIn("unrecognized arguments", said)

    def test_firmware_with_and_without_the_guide_is_firmware(self) -> None:
        """compile.sh says in the kind whether the Antenna Guide is in the image; -fw is from before there was one."""
        for build_id in ("0A1B2C3-guide", "0A1B2C3-noguide", "0A1B2C3-fw", "0A1B2C3-dirty-guide", "nogit-noguide"):
            said = self.assert_kind(firmware_image(build_id), "firmware", passes=True)
            self.assertIn(f"tag      V0.2-t {build_id}\n", said)
            self.assertIn(f"and under it: build {build_id}\n", said)

    def test_dirty_and_nogit_builds_are_marked(self) -> None:
        self.assertIn("warning: built from sources with changes", self.assert_kind(firmware_image("0A1B2C3-dirty-fw"), "firmware", passes=True))
        self.assertIn("warning: built without git", self.assert_kind(firmware_image("nogit-fw"), "firmware", passes=True))

    def test_eraser_needs_its_flag(self) -> None:
        image = make_image("V0.2-t 0A1B2C3-eraser", "V0.2-t", ERASER_TEXT)
        self.assert_kind(image, "eraser")
        self.assertIn("clears every saved calibration", self.assert_dry_run(image, False))
        self.assert_dry_run(image, False, "--allow-unknown")
        self.assert_dry_run(image, True, "--allow-eraser")

    def test_eraser_is_known_by_what_it_holds_whatever_its_tag_says(self) -> None:
        for tag in ("V0.2-t REF1234-fw", "V0.2-t REF1234-info", "V0.2-t 0A1B2C3-era-fw",
                    "V0.1 Dec 12 2026 15:39:59", ""):
            with self.subTest(tag=tag):
                image = make_image(tag, "V0.2-t", ERASER_TEXT, INFO_TEXT)
                self.assert_kind(image, "eraser")
                self.assertIn("clears every saved calibration", self.assert_dry_run(image, False))

    def test_info_is_not_a_firmware_but_may_be_sent(self) -> None:
        image = make_image("V0.2-t 0A1B2C3-info", "V0.2-t", INFO_TEXT)
        self.assert_kind(image, "info")
        self.assert_dry_run(image, True)

    def test_a_tag_that_the_file_does_not_bear_out_is_unknown(self) -> None:
        images = {
            "firmware tag, info text": make_image("V0.2-t 0A1B2C3-fw", "V0.2-t", INFO_TEXT),
            "info tag, no info text": make_image("V0.2-t 0A1B2C3-info", "V0.2-t"),
            "eraser tag, no eraser text": make_image("V0.2-t 0A1B2C3-eraser", "V0.2-t"),
            "firmware tag, no About line": make_image("V0.2-t 0A1B2C3-fw"),
            "firmware tag, another build's About line": make_image("V0.2-t 0A1B2C3-fw", "V0.2-tt"),
            "no kind in the id": make_image("V0.2-t 0A1B2C3", "V0.2-t"),
            "the tag twice": make_image("V0.2-t 0A1B2C3-fw", "V0.2-t") + firmware_image(),
        }
        for what, image in images.items():
            with self.subTest(what=what):
                self.assert_kind(image, "unknown")
                self.assertIn("--allow-unknown", self.assert_dry_run(image, False))
                self.assert_dry_run(image, False, "--allow-eraser")

    def test_old_and_untagged_files_are_unknown(self) -> None:
        for tag in ("V0.1 Dec 12 2026 09:32:12", ""):
            with self.subTest(tag=tag):
                image = make_image(tag, "V0.1")
                self.assert_kind(image, "unknown")
                self.assert_dry_run(image, False)
                self.assert_dry_run(image, True, "--allow-unknown")

    def test_a_file_that_is_no_program_is_never_sent(self) -> None:
        image = bytes(range(256)) * 16
        self.assert_kind(image, "unknown")
        self.assertIn("not a firmware image for this chip", self.assert_dry_run(image, False, "--allow-unknown"))

    def test_wrong_checksum_is_refused(self) -> None:
        for shared in (False, True):
            with self.subTest(shared=shared):
                path = self.put(firmware_image(), with_sum=False)
                self.put_sum(path, "0" * 64, shared=shared)
                for args in (["check"], ["flash", "--dry-run", "--allow-unknown", "--allow-eraser"]):
                    code, said = self.run_flasher(*args, "--file", path)
                    self.assertEqual(code, 1, said)
                    self.assertIn("the SHA-256 does not match", said)
                self.put_sum(path, shared=shared)
                code, said = self.run_flasher("check", "--file", path)
                self.assertEqual(code, 0, said)
                path.with_name("SHA256SUMS.txt" if shared else "image.bin.sha256").unlink()

    def test_checksum_list_names_follow_the_file_system(self) -> None:
        path = self.put(firmware_image(), with_sum=False)
        self.put_sum(path, "0" * 64, listed_as="IMAGE.BIN", shared=True)
        code, said = self.run_flasher("check", "--no-checksum", "--file", path)
        if os.path.normcase("A") == "a":
            self.assertEqual(code, 1, said)
            self.assertIn("the SHA-256 does not match", said)
        else:
            self.assertEqual(code, 0, said)
            self.assertIn("does not list it", said)

    def test_check_needs_no_pyserial(self) -> None:
        missing = self.stand_in("raise ImportError('no pyserial here')\n")
        path = self.put(firmware_image())
        code, said = self.run_flasher("check", "--file", path, modules=missing)
        self.assertEqual(code, 0, said)
        code, said = self.run_flasher("flash", "--dry-run", "--file", path, modules=missing)
        self.assertEqual(code, 0, said)
        code, said = self.run_flasher("--list", modules=missing)
        self.assertEqual(code, 1, said)
        self.assertIn("this needs pyserial", said)


class Ports(FlasherCase):
    def setUp(self) -> None:
        super().setUp()
        self.modules = self.stand_in(FAKE_SERIAL, FAKE_LIST_PORTS)

    def test_list_shows_device_ids_and_description(self) -> None:
        code, said = self.run_flasher("--list", modules=self.modules)
        self.assertEqual(code, 0, said)
        for device, ids, description in ((BOOT_PORT, "04b4:0008", "stand-in bootloader"),
                                         (ROM_PORT, "2e3c:df11", "stand-in ROM loader"),
                                         (PLAIN_PORT, "-", "stand-in plain port")):
            self.assertRegex(said, rf"(?m)^{device} +{ids} +{description}$")
        self.assertEqual(self.port_log(), [])

    def test_rom_loader_is_never_opened(self) -> None:
        spellings = [ROM_PORT, f" {ROM_PORT} "]
        if ON_WINDOWS:
            spellings += [ROM_PORT.lower(), f"\\\\.\\{ROM_PORT}", f"//./{ROM_PORT}", f"//./{ROM_PORT.lower()} "]
        image = self.put(firmware_image())
        for spelling in spellings:
            for flags in ([], ["--force-port"]):
                for action in (["info"], ["flash", "--file", image], ["flash", "--dry-run", "--file", image]):
                    with self.subTest(spelling=spelling, flags=flags, action=action[:2]):
                        code, said = self.run_flasher(*action, f"--port={spelling}", *flags, modules=self.modules)
                        self.assertEqual(code, 1, said)
                        self.assertIn("2e3c:df11 is the processor's own ROM loader", said)
                        self.assertEqual(self.port_log(), [])

    def test_a_port_the_system_does_not_list_is_never_opened(self) -> None:
        for flags in ([], ["--force-port"]):
            code, said = self.run_flasher("info", "--port", "COM77" if ON_WINDOWS else "/dev/ttyACM77", *flags, modules=self.modules)
            self.assertEqual(code, 1, said)
            self.assertIn("is not in the system's list of serial ports", said)
            self.assertEqual(self.port_log(), [])

    def test_refused_files_never_reach_a_port(self) -> None:
        eraser = make_image("V0.2-t REF1234-fw", "V0.2-t", ERASER_TEXT)
        damaged = self.put(firmware_image(), "damaged.bin")
        self.put_sum(damaged, "0" * 64)
        for path in (self.put(eraser, "eraser.bin"), self.put(make_image(), "unknown.bin"), damaged):
            with self.subTest(file=path.name):
                code, said = self.run_flasher("flash", "--port", BOOT_PORT, "--file", path, modules=self.modules)
                self.assertEqual(code, 1, said)
                self.assertEqual(self.port_log(), [])

    def test_flash_sends_the_v2_protocol_bytes(self) -> None:
        path = self.put(make_image("V0.2-t 0A1B2C3-fw", "V0.2-t", size=4873))
        code, said = self.run_flasher("flash", "--port", f" {BOOT_PORT.lower() if ON_WINDOWS else BOOT_PORT} ", "--file", path, modules=self.modules)
        self.assertEqual(code, 0, said)
        self.assertEqual(self.port_log()[0], f"open {BOOT_PORT}")
        self.assertEqual(self.sent(), wire_bytes(path.read_bytes()))
        self.assertLess(said.index(f"port {BOOT_PORT}: VID:PID 04b4:0008"), said.index("written "))
        self.assertLess(said.index("kind     firmware"), said.index(f"port {BOOT_PORT}"))
        # The restart is the moment a held jog starts the ROM loader: the warning comes before it
        self.assertIn("NanoVNA V2 family bootloader", said)
        self.assertLess(said.index("keep your hands off the jog until the menu shows"), said.index("done: the unit is restarting"))
        self.assertEqual(self.port_log()[-1], "write 20ef5e")

    def test_dry_run_and_info_only_ask_who_is_there(self) -> None:
        path = self.put(firmware_image())
        for action in (["flash", "--dry-run", "--file", path], ["info"]):
            with self.subTest(action=action[0]):
                self.log.unlink(missing_ok=True)
                code, said = self.run_flasher(*action, "--port", BOOT_PORT, modules=self.modules)
                self.assertEqual(code, 0, said)
                self.assertIn(f"port {BOOT_PORT}: VID:PID 04b4:0008", said)
                self.assertEqual(self.sent(), ASK_IDENTITY)
                self.assertNotIn("nothing sent", said)      # the question was sent, and the dry run says so
                if action[0] == "flash":
                    self.assertIn("it was asked what it is, nothing else was sent", said)

    def test_a_port_that_is_not_the_bootloaders_is_opened_only_when_forced(self) -> None:
        path = self.put(firmware_image())
        for device, ids in ((PLAIN_PORT, "not known"), (OTHER_PORT, "1a86:55d3"), (RUNNING_PORT, "1209:0001")):
            for action in (["flash", "--file", path], ["flash", "--dry-run", "--file", path], ["info"]):
                with self.subTest(device=device, action=action[:2]):
                    self.log.unlink(missing_ok=True)
                    code, said = self.run_flasher(*action, "--port", device, modules=self.modules)
                    self.assertEqual(code, 1, said)
                    self.assertIn(f"port {device}: VID:PID {ids}", said)
                    self.assertIn("Nothing sent", said)
                    self.assertEqual(self.port_log(), [])
        code, said = self.run_flasher("info", "--port", RUNNING_PORT, modules=self.modules)
        self.assertIn("is the id of a unit running DipStick or AetherVNA, not of the bootloader (04b4:0008)", said)
        self.assertIn("with the jog pushed straight in", said)
        code, said = self.run_flasher("info", "--port", PLAIN_PORT, "--force-port", modules=self.modules)
        self.assertEqual(code, 0, said)
        self.assertIn("warning: using a port that is not the bootloader's 04b4:0008", said)
        self.assertEqual(self.sent(), ASK_IDENTITY)

    def test_force_port_leaves_the_file_rules_alone(self) -> None:
        """--force-port is about the port only: a file that is refused without it is refused with it, unopened."""
        eraser = self.put(make_image("V0.2-t 0A1B2C3-eraser", "V0.2-t", ERASER_TEXT), "eraser.bin")
        unsummed = self.put(firmware_image(), "unsummed.bin", with_sum=False)
        for path, why in ((self.put(make_image(), "unknown.bin"), "--allow-unknown"), (eraser, "--allow-eraser"),
                          (unsummed, "--no-checksum")):
            for device in (PLAIN_PORT, BOOT_PORT):
                with self.subTest(file=path.name, device=device):
                    code, said = self.run_flasher("flash", "--port", device, "--force-port", "--file", path, modules=self.modules)
                    self.assertEqual(code, 1, said)
                    self.assertIn(why, said)
                    self.assertEqual(self.port_log(), [])

    def test_force_port_on_running_firmware_only_asks_who_is_there(self) -> None:
        for device in (RUNNING_PORT, PLAIN_PORT):
            with self.subTest(device=device):
                self.log.unlink(missing_ok=True)
                code, said = self.run_flasher("flash", "--port", device, "--force-port", "--file", self.put(firmware_image()),
                                              modules=self.modules, identity=FIRMWARE_RUNNING)
                self.assertEqual(code, 1, said)
                self.assertIn("the unit is running its firmware, not the bootloader", said)
                self.assertEqual(self.port_log()[0], f"open {device}")
                self.assertEqual(self.sent(), ASK_IDENTITY)

    def test_ids_compare_whatever_their_letter_case(self) -> None:
        """A system that lists the ROM loader's id in upper case must not get past the refusal."""
        sys.path.insert(0, str(LV_FLASH.parent))
        sys.dont_write_bytecode = True
        try:
            import lv_flash
        finally:
            sys.path.pop(0)
        for force in (False, True):
            with self.assertRaisesRegex(RuntimeError, "ROM loader"):
                lv_flash.check_port("X", "2E3C:DF11", force)
        with self.assertLogs("lv_flash", level="INFO") as seen:
            lv_flash.check_port("X", "04B4:0008", False)
        self.assertNotIn("warning", " ".join(seen.output))

    def test_nothing_is_written_to_running_firmware(self) -> None:
        code, said = self.run_flasher("flash", "--port", BOOT_PORT, "--file", self.put(firmware_image()),
                                      modules=self.modules, identity=FIRMWARE_RUNNING)
        self.assertEqual(code, 1, said)
        self.assertIn("not the bootloader", said)
        self.assertEqual(self.sent(), ASK_IDENTITY)


@unittest.skipUnless(shutil.which("sh"), "no POSIX sh on the path")
class CompileIds(unittest.TestCase):
    def refused(self, *args: str, **settings: str) -> str:
        """compile.sh must stop with code 2 before it compiles; the compiler named here does not exist."""
        env = {name: value for name, value in os.environ.items() if name not in ("VERSION", "BUILD_ID", "GUIDE")}
        env.update(settings, CROSS="no-such-compiler-")
        done = subprocess.run(["sh", "compile.sh", *args], cwd=REPO / "LITEVNA64", env=env, capture_output=True,
                              text=True, timeout=60, check=False)
        self.assertEqual(done.returncode, 2, done.stdout + done.stderr)
        return done.stderr

    def test_forced_id_must_end_in_the_kind_being_built(self) -> None:
        self.assertIn("must end in -eraser", self.refused("eraser", BUILD_ID="REF1234-guide"))
        self.assertIn("must end in -info", self.refused("info", BUILD_ID="REF1234-guide"))
        self.assertIn("must end in -guide", self.refused(BUILD_ID="REF1234-eraser"))
        self.assertIn("must end in -guide", self.refused(BUILD_ID="REF1234"))

    def test_the_firmware_kind_says_whether_the_guide_is_in_it(self) -> None:
        self.assertIn("must end in -guide", self.refused(BUILD_ID="REF1234-noguide"))
        self.assertIn("must end in -guide", self.refused(GUIDE="1", BUILD_ID="REF1234-noguide"))
        self.assertIn("must end in -noguide", self.refused(GUIDE="0", BUILD_ID="REF1234-guide"))
        # -fw was the firmware's kind before there was a guide: lv_flash.py still knows such files, nothing builds them
        self.assertIn("must end in -guide", self.refused(BUILD_ID="REF1234-fw"))
        self.assertIn("must end in -noguide", self.refused(GUIDE="0", BUILD_ID="REF1234-fw"))
        # the eraser and the info image have no guide either way
        self.assertIn("must end in -eraser", self.refused("eraser", GUIDE="0", BUILD_ID="REF1234-noguide"))
        self.assertIn("must end in -info", self.refused("info", GUIDE="1", BUILD_ID="REF1234-guide"))

    def test_guide_takes_0_or_1(self) -> None:
        for value in ("2", "yes", "01", "-1"):
            self.assertIn(f"GUIDE is '{value}'", self.refused(GUIDE=value, BUILD_ID="REF1234-guide"))

    def test_bad_names_are_refused(self) -> None:
        self.assertIn("is not a kind of image", self.refused("bogus"))
        self.assertIn("longer than 11 characters", self.refused(VERSION="V0.2-toolong", BUILD_ID="REF1234-guide"))
        self.assertIn("longer than 40 characters", self.refused(BUILD_ID="X" * 35 + "-guide"))
        self.assertIn("letters, digits and", self.refused(BUILD_ID="REF 1234-guide"))


@unittest.skipUnless(shutil.which("sh") and shutil.which("git"), "no POSIX sh or no git on the path")
class CompileInACopy(unittest.TestCase):
    """compile.sh in a small git repository of its own, so that nothing in this one's build folder is touched."""

    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.port = self.root / "LITEVNA64"
        self.port.mkdir()
        (self.root / "vna_modules").mkdir()
        (self.port / "compile.sh").write_bytes((REPO / "LITEVNA64" / "compile.sh").read_bytes().replace(b"\r\n", b"\n"))
        (self.port / ".gitignore").write_text("build/\n", encoding="ascii")
        (self.root / "vna_modules" / "source.c").write_text("int one;\n", encoding="ascii")
        self.git("init", "-q")
        self.git("add", "-A")
        self.git("-c", "user.name=check", "-c", "user.email=check@example.invalid", "-c", "commit.gpgsign=false",
                 "commit", "-q", "-m", "a commit to build from")
        self.commit = self.git("rev-parse", "--short=7", "HEAD").strip().upper()

    def git(self, *args: str) -> str:
        done = subprocess.run(["git", "-c", "core.autocrlf=false", *args], cwd=self.root, capture_output=True, text=True,
                              timeout=60, check=False)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
        return done.stdout

    def compile(self, build_id: str, guide: str = "1") -> tuple[int, str]:
        """Code 2 is a refusal. Past the refusals the build stops at the compiler, which does not exist."""
        env = {name: value for name, value in os.environ.items() if name != "VERSION"}
        env.update(BUILD_ID=build_id, GUIDE=guide, CROSS="no-such-compiler-")
        done = subprocess.run(["sh", "compile.sh"], cwd=self.port, env=env, capture_output=True, text=True, timeout=60,
                              check=False)
        self.assertNotEqual(done.returncode, 0, done.stdout + done.stderr)
        return done.returncode, done.stderr

    def test_a_forced_id_cannot_name_another_commit_or_hide_changes(self) -> None:
        other = ("1" if self.commit[0] != "1" else "2") + self.commit[1:]
        for build_id in (f"{self.commit}-guide", f"{self.commit.lower()}-guide", "REF1234-guide"):
            self.assertNotEqual(self.compile(build_id)[0], 2, build_id)
        self.assertNotEqual(self.compile(f"{self.commit}-noguide", guide="0")[0], 2)
        code, said = self.compile(f"{other}-guide")
        self.assertEqual(code, 2, said)
        self.assertIn(f"the one checked out is {self.commit}", said)
        (self.root / "vna_modules" / "source.c").write_text("int two;\n", encoding="ascii")
        code, said = self.compile(f"{self.commit}-guide")
        self.assertEqual(code, 2, said)
        self.assertIn("must say -dirty", said)
        for build_id in (f"{self.commit}-dirty-guide", "REF1234-guide"):
            self.assertNotEqual(self.compile(build_id)[0], 2, build_id)
        self.assertNotEqual(self.compile(f"{self.commit}-dirty-noguide", guide="0")[0], 2)

    def test_a_build_that_stops_leaves_no_files_of_an_earlier_one(self) -> None:
        build = self.port / "build"
        build.mkdir()
        endings = (".bin", ".bin.sha256", ".elf", ".map")
        mine = [build / f"LiteVNA64_DipStick-V0.2-m1-REF1234-guide{ending}" for ending in endings]
        without = [build / f"LiteVNA64_DipStick-V0.2-m1-REF1234-noguide{ending}" for ending in endings]
        others = [build / "LiteVNA64_DipStick-V0.2-m1-REF5678-guide.bin", build / "LiteVNA64_Eraser-V0.2-m1-REF1234-eraser.bin",
                  build / "LiteVNA64_DipStick-V0.2-m1-REF1234-fw.bin"]
        for path in mine + without + others:
            path.write_bytes(b"from an earlier build")
        code, said = self.compile("REF1234-guide")
        self.assertNotEqual(code, 2, said)
        self.assertEqual([path.name for path in mine if path.exists()], [])
        # the build without the guide has another name: neither build removes or overwrites the other's files
        self.assertEqual([path.exists() for path in without], [True] * 4)
        code, said = self.compile("REF1234-noguide", guide="0")
        self.assertNotEqual(code, 2, said)
        self.assertEqual([path.name for path in without if path.exists()], [])
        self.assertEqual([path.exists() for path in others], [True, True, True])


if __name__ == "__main__":
    unittest.main(verbosity=1)
