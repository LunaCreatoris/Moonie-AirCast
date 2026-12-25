"""Shared test helpers: a temporary sandbox with a fake adb first on PATH, and the tool run in a subprocess."""

import json
import os
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
TOOL = TESTS.parent / "aircast_device.py"
ADDR = "192.0.2.10:5555"
PACKAGE = "fr.lunacreatoris.moonie.aircast"


class Sandbox(unittest.TestCase):
    """Each test gets its own folder, fake adb and build root, so the tests run in parallel safely."""

    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)
        self.bin = self.root / "bin"
        self.bin.mkdir()
        fake = self.bin / "adb"
        fake.write_text(f"#!{sys.executable}\nimport runpy\nrunpy.run_path({str(TESTS / 'fake_adb.py')!r}, "
                        "run_name='__main__')\n", encoding="utf-8")
        fake.chmod(fake.stat().st_mode | stat.S_IXUSR)
        self.log = self.root / "adb.log"
        self.log.write_text("", encoding="utf-8")
        self.scenario_file = self.root / "scenario.json"
        self.scenario([])
        self.build = self.root / "build"
        self.env = {
            "PATH": f"{self.bin}{os.pathsep}{os.environ.get('PATH', '')}",
            "FAKE_ADB_LOG": str(self.log),
            "FAKE_ADB_SCENARIO": str(self.scenario_file),
            "AIRCAST_BUILD_ROOT": str(self.build),
            "SHIELD_ADDR": ADDR,
            "AIRCAST_PROBE_WAIT_S": "0",
            "PYTHONDONTWRITEBYTECODE": "1",
        }

    def tearDown(self):
        self._tmp.cleanup()

    def scenario(self, rules):
        self.scenario_file.write_text(json.dumps(rules), encoding="utf-8")

    def connect_rules(self, addr=ADDR):
        return [
            {"args": ["connect", addr], "stdout": f"connected to {addr}\n"},
            {"args": ["-s", addr, "get-state"], "stdout": "device\n"},
        ]

    def run_tool(self, *args, env=None, stdin=""):
        full = dict(self.env)
        full.update(env or {})
        full = {k: v for k, v in full.items() if v is not None}
        return subprocess.run([sys.executable, str(TOOL), *args], capture_output=True, text=True,
                              env=full, input=stdin, timeout=60)

    def calls(self):
        return [json.loads(line) for line in self.log.read_text(encoding="utf-8").splitlines()]


# --- Synthetic ELF and APK fixtures -------------------------------------------------------------------------

MACHINES = {"arm64-v8a": (2, 183), "armeabi-v7a": (1, 40), "x86_64": (2, 62), "x86": (1, 3)}


def make_elf(abi, align=16384, loads=2, needed=None):
    """A minimal little-endian ELF shared object with `loads` PT_LOAD segments aligned to `align`. With `needed`
    (a list of library names), it also carries a PT_DYNAMIC segment whose DT_NEEDED entries name them; the first
    PT_LOAD then maps the whole file at address 0, so the string table resolves."""
    elf_class, machine = MACHINES[abi]
    ehsize, phentsize = (64, 56) if elf_class == 2 else (52, 32)
    phnum = loads + (1 if needed is not None else 0)
    strtab = b"\0" + b"".join(name.encode() + b"\0" for name in (needed or []))
    strtab_off = ehsize + phnum * phentsize
    dyn_off = strtab_off + len(strtab)
    tags = []
    pos = 1
    for name in needed or []:
        tags.append((1, pos))  # DT_NEEDED
        pos += len(name.encode()) + 1
    tags += [(5, strtab_off), (10, len(strtab)), (0, 0)]  # DT_STRTAB, DT_STRSZ, DT_NULL
    if elf_class == 2:
        dynamic = b"".join(struct.pack("<qQ", tag, val) for tag, val in tags)
    else:
        dynamic = b"".join(struct.pack("<iI", tag, val) for tag, val in tags)
    size = dyn_off + len(dynamic) + 64
    if elf_class == 2:
        header = b"\x7fELF" + bytes([2, 1, 1]) + bytes(9)
        header += struct.pack("<HHIQQQIHHHHHH", 3, machine, 1, 0, ehsize, 0, 0, ehsize, phentsize, phnum, 0, 0, 0)
        phdrs = b"".join(struct.pack("<IIQQQQQQ", 1, 5, 0, 0, 0, size if i == 0 else 0, size if i == 0 else 0,
                                     align) for i in range(loads))
        if needed is not None:
            phdrs += struct.pack("<IIQQQQQQ", 2, 6, dyn_off, dyn_off, dyn_off, len(dynamic), len(dynamic), 8)
    else:
        header = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
        header += struct.pack("<HHIIIIIHHHHHH", 3, machine, 1, 0, ehsize, 0, 0, ehsize, phentsize, phnum, 0, 0, 0)
        phdrs = b"".join(struct.pack("<IIIIIIII", 1, 0, 0, 0, size if i == 0 else 0, size if i == 0 else 0, 5,
                                     align) for i in range(loads))
        if needed is not None:
            phdrs += struct.pack("<IIIIIIII", 2, dyn_off, dyn_off, dyn_off, len(dynamic), len(dynamic), 6, 4)
    if needed is None:
        return header + phdrs + bytes(64)
    return header + phdrs + strtab + dynamic + bytes(64)


def make_apk(path, libs, stored_align=None, deflate=True):
    """Writes an APK-like zip. libs maps entry names to bytes. stored_align stores .so files uncompressed,
    padded so their data starts on that boundary (or one byte off it when negative)."""
    with zipfile.ZipFile(path, "w") as archive:
        archive.writestr("AndroidManifest.xml", b"manifest")
        archive.writestr("classes.dex", b"dex")
        for name, data in libs.items():
            info = zipfile.ZipInfo(name, date_time=(2020, 1, 1, 0, 0, 0))
            if stored_align is None:
                info.compress_type = zipfile.ZIP_DEFLATED if deflate else zipfile.ZIP_STORED
            else:
                info.compress_type = zipfile.ZIP_STORED
                align = abs(stored_align)
                start = archive.start_dir + 30 + len(name.encode()) + 4
                pad = (-start) % align
                if stored_align < 0:
                    pad = pad + 1
                # Android's zipalign extra field id 0xd935, sized to push the data onto the boundary.
                info.extra = struct.pack("<HH", 0xD935, pad) + bytes(pad)
            archive.writestr(info, data)
    return path


def good_libs(abis=("arm64-v8a", "armeabi-v7a", "x86_64")):
    return {f"lib/{abi}/libaircast.so": make_elf(abi, 16384 if abi == "arm64-v8a" else 4096) for abi in abis}
