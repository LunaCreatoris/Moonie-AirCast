#!/usr/bin/env python3
"""Device tooling for Moonie AirCast: drives an Android TV box over network adb, checks the APK.

Run through the `just device-*` and `just apk-check` recipes, which start it in Docker. Every adb call goes
through the `adb` found on PATH (the build image carries the pinned platform tools), so the tests can put a
fake one first on PATH. The box address comes from the SHIELD_ADDR environment variable.

Exit codes: 0 success, 1 a check failed or adb refused, 2 bad usage or configuration.
"""

from __future__ import annotations

import argparse
import datetime
import io
import json
import os
import re
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import tarfile
import time
import zipfile
import zlib
from pathlib import Path

PACKAGE = "fr.lunacreatoris.moonie.aircast"
# The broadcast the app's ProbeReceiver answers, and the logcat tag of its one-line JSON answer.
PROBE_ACTION = PACKAGE + ".action.PROBE"
PROBE_TAG = "AircastProbe"
PROBE_SCHEMA = 1
PROBE_REQUIRED_KEYS = ("probe", "nonce", "package", "versionName", "versionCode", "nativeVersion",
                       "nativeAbi", "sdkInt", "overlayAllowed")
# Intent.FLAG_INCLUDE_STOPPED_PACKAGES: an app that was installed but never launched still gets the probe.
FLAG_INCLUDE_STOPPED_PACKAGES = 32
# The app's logcat tags, shown by `logs`; AndroidRuntime carries the crash traces. "aircast" is the native
# library's tag (native/src/android/log_android.h), which also carries UxPlay's lines, prefixed "uxplay: ".
LOG_TAGS = ("Aircast", "AircastNative", "AircastEngine", PROBE_TAG, "aircast")
# The app's one activity; opening it starts the receiver service.
MIRROR_ACTIVITY = PACKAGE + "/.mirror.MirrorActivity"
# The system property the receiver reads its log level from when it starts, and the levels it takes.
LOG_LEVEL_PROP = "debug.aircast.log"
LOG_LEVELS = ("error", "warn", "info", "debug", "off")
# Where `reinstall` keeps the app's files/ while the app is uninstalled (and after, in case of need).
BACKUP_NAME = "files.tar"
DEFAULT_ADB_PORT = 5555
NATIVE_LIB = "libaircast.so"
PAGE_16K = 16384
PAGE_4K = 4096
# ELF class (1 = 32-bit, 2 = 64-bit) and e_machine of each Android ABI.
ABI_ELF = {
    "arm64-v8a": (2, 183),
    "armeabi-v7a": (1, 40),
    "x86_64": (2, 62),
    "x86": (1, 3),
}
# The only libraries a native library of the APK may need (DT_NEEDED): the NDK system libraries the app uses.
# Anything else, libc++_shared.so first, would have to ship in the APK; the C++ runtime is linked statically.
SYSTEM_LIBS = frozenset({"libc.so", "libm.so", "libdl.so", "liblog.so", "libandroid.so", "libmediandk.so",
                         "libaaudio.so", "libEGL.so", "libGLESv2.so"})
# ABIs whose native libraries must be 16 KB aligned: newer Android versions refuse to load them otherwise on 16 KB
# page devices.
ABIS_16K = ("arm64-v8a",)

SCRIPT_DIR = Path(__file__).resolve().parent
REPO = SCRIPT_DIR.parent.parent


class ToolError(Exception):
    """A failure with a message for the user and an exit code."""

    def __init__(self, message: str, code: int = 1):
        super().__init__(message)
        self.code = code


def repo_path(env_key: str, default: Path) -> Path:
    value = os.environ.get(env_key)
    return Path(value) if value else default


def abis_file() -> Path:
    return repo_path("AIRCAST_ABIS_FILE", REPO / "config" / "abis.txt")


def build_dir() -> Path:
    return repo_path("AIRCAST_BUILD_ROOT", REPO / "build")


def read_abis(path: Path) -> list[str]:
    abis = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            abis.append(line)
    if not abis:
        raise ToolError(f"{path}: no ABI listed", 2)
    return abis


# --- Device address ---------------------------------------------------------------------------------------

def parse_host_port(value: str, default_port: int | None) -> tuple[str, int]:
    """Splits host[:port], accepting [ipv6]:port; raises ToolError on a malformed value."""
    value = value.strip()
    # Whitespace and control characters (terminal escapes) are refused: the address is printed and reported.
    if not value or any(c.isspace() or not c.isprintable() for c in value):
        raise ToolError(f"malformed address {value!r}", 2)
    port: int | None = default_port
    if value.startswith("["):
        end = value.find("]")
        if end < 0:
            raise ToolError(f"malformed address {value!r}", 2)
        host, rest = value[1:end], value[end + 1:]
        if rest:
            if not rest.startswith(":"):
                raise ToolError(f"malformed address {value!r}", 2)
            port = parse_port(rest[1:], value)
    elif value.count(":") == 1:
        host, port_text = value.split(":")
        port = parse_port(port_text, value)
    elif ":" in value:
        host = value  # bare IPv6 address
    else:
        host = value
    if not host:
        raise ToolError(f"malformed address {value!r}", 2)
    if port is None:
        raise ToolError(f"address {value!r} needs a port", 2)
    return host, port


def is_ascii_number(text: str) -> bool:
    """True for ASCII digits only: str.isdigit() also accepts superscripts, which int() refuses."""
    return re.fullmatch(r"[0-9]+", text) is not None


def parse_port(text: str, whole: str) -> int:
    if not is_ascii_number(text) or not 0 < int(text) < 65536:
        raise ToolError(f"malformed port in {whole!r}", 2)
    return int(text)


def join_host_port(host: str, port: int) -> str:
    return f"[{host}]:{port}" if ":" in host else f"{host}:{port}"


def device_address() -> str:
    value = os.environ.get("SHIELD_ADDR", "").strip()
    if not value:
        raise ToolError(
            "SHIELD_ADDR is not set. Set it to the box address, for example "
            "SHIELD_ADDR=192.0.2.50 (port 5555 by default) or SHIELD_ADDR=192.0.2.50:5555.", 2)
    host, port = parse_host_port(value, DEFAULT_ADB_PORT)
    return join_host_port(host, port)


# --- adb ----------------------------------------------------------------------------------------------------

def adb_path() -> str:
    found = shutil.which("adb")
    if found:
        return found
    raise ToolError("adb not found on PATH: run the recipe through just, in the build image that carries adb", 2)


def wait_for_server() -> None:
    """In the recipes, the adb server runs in its own container; wait for it rather than start a local one."""
    if os.environ.get("AIRCAST_EXPECT_SERVER") != "1":
        return
    port = int(os.environ.get("AIRCAST_ADB_SERVER_PORT", "5037"))
    deadline = time.monotonic() + float(os.environ.get("AIRCAST_SERVER_WAIT_S", "15"))
    while True:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=1):
                return
        except OSError:
            if time.monotonic() > deadline:
                raise ToolError(f"the adb server container does not answer on port {port}", 1)
            time.sleep(0.2)


def adb(*args: str, check: bool = True) -> subprocess.CompletedProcess:
    proc = subprocess.run([adb_path(), *args], capture_output=True, text=True)
    if check and proc.returncode != 0:
        detail = (proc.stderr or proc.stdout).strip()
        raise ToolError(f"adb {' '.join(args)} failed ({proc.returncode}): {detail}")
    return proc


def adb_shell(addr: str, *args: str) -> str:
    return adb("-s", addr, "shell", *args).stdout


def adb_bytes(*args: str, stdin=None) -> subprocess.CompletedProcess:
    """An adb call whose output is binary (exec-out), or that reads a file on its input (exec-in)."""
    return subprocess.run([adb_path(), *args], capture_output=True, stdin=stdin)


def connect(addr: str) -> None:
    out = adb("connect", addr, check=False)
    text = (out.stdout + out.stderr).strip()
    if "connected to" not in text:
        if "authenticate" in text:
            raise ToolError(f"{addr} refused the key: accept the debugging prompt on the TV, then retry.")
        raise ToolError(f"cannot connect to {addr}: {text}")
    state = adb("-s", addr, "get-state", check=False)
    status = (state.stdout + state.stderr).strip()
    if state.returncode != 0 or status != "device":
        if "unauthorized" in status:
            raise ToolError(f"{addr} is unauthorized: accept the debugging prompt on the TV "
                            "(tick 'Always allow'), then retry.")
        raise ToolError(f"{addr} is not ready: {status}")


def connected_address() -> str:
    addr = device_address()
    wait_for_server()
    connect(addr)
    return addr


# --- Commands ---------------------------------------------------------------------------------------------

def cmd_pair(args: argparse.Namespace) -> int:
    code = args.code.strip()
    if not re.fullmatch(r"\d{6}", code):
        raise ToolError("the pairing code is the 6 digits shown on the TV", 2)
    target = args.address.strip()
    # Any digit (superscripts included) means a bare port: parse_port refuses the non-ASCII ones.
    if target.isdigit():
        port = parse_port(target, target)
        host, _ = parse_host_port(device_address(), DEFAULT_ADB_PORT)
        addr = join_host_port(host, port)
    else:
        addr = join_host_port(*parse_host_port(target, None))
    wait_for_server()
    out = adb("pair", addr, code, check=False)
    text = (out.stdout + out.stderr).strip()
    if "Successfully paired" not in text:
        raise ToolError(f"pairing with {addr} failed: {text}")
    print(f"Paired with {addr}. Now run: just device-connect")
    return 0


def cmd_connect(_: argparse.Namespace) -> int:
    addr = connected_address()
    print(f"Connected to {addr}.")
    return 0


def cmd_disconnect(_: argparse.Namespace) -> int:
    addr = device_address()
    wait_for_server()
    out = adb("disconnect", addr, check=False)
    print((out.stdout + out.stderr).strip() or f"Disconnected from {addr}.")
    return 0


def find_apks(explicit: list[str]) -> list[Path]:
    if explicit:
        apks = [Path(p) for p in explicit]
        missing = [str(p) for p in apks if not p.is_file()]
        if missing:
            raise ToolError(f"APK not found: {', '.join(missing)}", 2)
        return apks
    out_dir = build_dir() / "out"
    apks = sorted(out_dir.glob("*.apk")) if out_dir.is_dir() else []
    if not apks:
        raise ToolError(f"no APK in {out_dir}: run `just build` first", 2)
    return apks


def one_apk(explicit: str | None, recipe: str) -> Path:
    apks = find_apks([explicit] if explicit else [])
    if len(apks) > 1:
        names = ", ".join(p.name for p in apks)
        raise ToolError(f"several APKs in build/out ({names}): name one, just {recipe} <apk>", 2)
    return apks[0]


def cmd_install(args: argparse.Namespace) -> int:
    device_address()
    apk = one_apk(args.apk, "device-install")
    addr = connected_address()
    out = adb("-s", addr, "install", "-r", str(apk), check=False)
    text = (out.stdout + out.stderr).strip()
    if out.returncode != 0 or "Success" not in text:
        if "INSTALL_FAILED_UPDATE_INCOMPATIBLE" in text:
            raise ToolError(
                "the app on the box is signed with another key than this APK, so Android refuses to update it "
                "(INSTALL_FAILED_UPDATE_INCOMPATIBLE). Builds sign with the debug key kept in the Docker volume "
                "moonie-aircast-debug-keystore; an app installed before that volume existed, or from another "
                "computer, carries another key. To replace it, run just device-reinstall: it backs up the app's "
                "files, uninstalls it, installs this APK, restores the files and grants the overlay again.")
        raise ToolError(f"install failed: {text}")
    print(f"Installed {apk.name} on {addr}.")
    return 0


def backup_files(addr: str, backup: Path) -> bool:
    """Saves the app's files/ to backup; False when the app has none. Raises before anything is uninstalled."""
    probe = adb("-s", addr, "shell", "run-as", PACKAGE, "ls", "-d", "files", check=False)
    text = (probe.stdout + probe.stderr).strip()
    if probe.returncode != 0:
        if "No such file" in text:
            return False
        raise ToolError(f"cannot back up the app's files with run-as ({text}): nothing was uninstalled")
    out = adb_bytes("-s", addr, "exec-out", "run-as", PACKAGE, "tar", "-cf", "-", "files")
    if out.returncode != 0 or not out.stdout:
        detail = out.stderr.decode("utf-8", "replace").strip()
        raise ToolError(f"cannot back up the app's files ({detail or 'empty archive'}): nothing was uninstalled")
    try:
        with tarfile.open(fileobj=io.BytesIO(out.stdout)) as archive:
            archive.getmembers()
    except tarfile.TarError as error:
        raise ToolError(f"the backup of the app's files is not a readable archive ({error}): "
                        "nothing was uninstalled") from None
    backup.parent.mkdir(parents=True, exist_ok=True)
    backup.write_bytes(out.stdout)
    return True


def cmd_reinstall(args: argparse.Namespace) -> int:
    device_address()
    apk = one_apk(args.apk, "device-reinstall")
    addr = connected_address()
    backup = build_dir() / "device-backup" / BACKUP_NAME
    installed = adb("-s", addr, "shell", "pm", "path", PACKAGE, check=False).stdout.startswith("package:")
    saved = False
    if installed:
        saved = backup_files(addr, backup)
        if saved:
            print(f"Backed up the app's files to {backup}.")
        out = adb("-s", addr, "uninstall", PACKAGE, check=False)
        text = (out.stdout + out.stderr).strip()
        if out.returncode != 0 or "Success" not in text:
            raise ToolError(f"uninstall failed: {text}" + (f"; the files are kept in {backup}" if saved else ""))
    keep = f"; the app's files are kept in {backup}" if saved else ""
    out = adb("-s", addr, "install", str(apk), check=False)
    text = (out.stdout + out.stderr).strip()
    if out.returncode != 0 or "Success" not in text:
        raise ToolError(f"install failed: {text}{keep}")
    if saved:
        with backup.open("rb") as handle:
            restored = adb_bytes("-s", addr, "exec-in", "run-as", PACKAGE, "tar", "-xf", "-", stdin=handle)
        if restored.returncode != 0:
            detail = (restored.stdout + restored.stderr).decode("utf-8", "replace").strip()
            raise ToolError(f"could not restore the app's files ({detail}){keep}")
        print("Restored the app's files.")
    grant(addr)
    print(f"Reinstalled {apk.name} on {addr}.")
    return 0


def logcat_filter() -> list[str]:
    return ["-v", "threadtime", *[f"{tag}:V" for tag in LOG_TAGS], "AndroidRuntime:E", "*:S"]


def cmd_logs(args: argparse.Namespace) -> int:
    addr = connected_address()
    command = [adb_path(), "-s", addr, "logcat", *(["-d"] if args.dump else []), *logcat_filter()]
    try:
        return subprocess.run(command).returncode
    except KeyboardInterrupt:
        return 0


def grant(addr: str) -> None:
    adb_shell(addr, "appops", "set", PACKAGE, "SYSTEM_ALERT_WINDOW", "allow")
    state = adb_shell(addr, "appops", "get", PACKAGE, "SYSTEM_ALERT_WINDOW")
    if "allow" not in state:
        raise ToolError(f"SYSTEM_ALERT_WINDOW is still not allowed: {state.strip()}")
    print("Display over other apps: allowed.")


def cmd_grant(_: argparse.Namespace) -> int:
    grant(connected_address())
    return 0


def start_app(addr: str) -> None:
    # am start exits 0 even when the activity does not exist: its output tells. Over the adb shell protocol
    # (Android 7+) its "Error:" lines come on stderr, so both streams are read.
    proc = adb("-s", addr, "shell", "am", "start", "-n", MIRROR_ACTIVITY)
    out = proc.stdout + proc.stderr
    if "Error" in out:
        raise ToolError(f"cannot start {MIRROR_ACTIVITY}: {out.strip()}")


def cmd_start(_: argparse.Namespace) -> int:
    addr = connected_address()
    start_app(addr)
    print(f"Started {MIRROR_ACTIVITY} on {addr}.")
    return 0


def cmd_log_level(args: argparse.Namespace) -> int:
    level = args.level.strip().lower()
    if level not in LOG_LEVELS:
        raise ToolError(f"unknown log level {args.level!r}: use error, warn, info, debug or off", 2)
    addr = connected_address()
    adb_shell(addr, "setprop", LOG_LEVEL_PROP, level)
    now = adb_shell(addr, "getprop", LOG_LEVEL_PROP).strip()
    if now != level:
        raise ToolError(f"{LOG_LEVEL_PROP} is {now!r} on the box, not {level!r}")
    # The receiver reads the level when it starts: stop the app, then open it again, which starts the service.
    adb_shell(addr, "am", "force-stop", PACKAGE)
    start_app(addr)
    print(f"Log level {level} ({LOG_LEVEL_PROP}); the receiver was restarted.")
    return 0


def parse_abilist(text: str) -> list[str]:
    return [abi for abi in text.strip().split(",") if abi]


def parse_primary_abi(dumpsys: str) -> str | None:
    """Returns the installed package's primaryCpuAbi, None when the package is missing or has no native code."""
    match = re.search(r"^\s*primaryCpuAbi=(\S+)", dumpsys, re.MULTILINE)
    if not match or match.group(1) == "null":
        return None
    return match.group(1)


def parse_probe(logcat: str, nonce: str) -> dict | None:
    """Finds the ProbeReceiver answer carrying this nonce in raw logcat output; the last one wins."""
    found = None
    for line in logcat.splitlines():
        line = line.strip()
        start = line.find("{")
        if start < 0:
            continue
        try:
            data = json.loads(line[start:])
        except json.JSONDecodeError:
            continue
        if isinstance(data, dict) and data.get("nonce") == nonce:
            found = data
    if found is None:
        return None
    missing = [key for key in PROBE_REQUIRED_KEYS if key not in found]
    if missing:
        raise ToolError(f"probe answer lacks {', '.join(missing)}: {json.dumps(found, sort_keys=True)}")
    if found["probe"] != PROBE_SCHEMA:
        raise ToolError(f"probe answer has schema {found['probe']!r}, expected {PROBE_SCHEMA}")
    return found


def cmd_probe(_: argparse.Namespace) -> int:
    addr = connected_address()
    abilist = parse_abilist(adb_shell(addr, "getprop", "ro.product.cpu.abilist"))
    dumpsys = adb_shell(addr, "dumpsys", "package", PACKAGE)
    if f"Package [{PACKAGE}]" not in dumpsys:
        raise ToolError(f"{PACKAGE} is not installed: run just device-install")
    primary = parse_primary_abi(dumpsys)
    nonce = os.environ.get("AIRCAST_PROBE_NONCE") or secrets.token_hex(8)
    adb_shell(addr, "am", "broadcast", "-a", PROBE_ACTION, "-p", PACKAGE,
              "-f", str(FLAG_INCLUDE_STOPPED_PACKAGES), "--es", "nonce", nonce)
    tries = int(os.environ.get("AIRCAST_PROBE_TRIES", "20"))
    wait = float(os.environ.get("AIRCAST_PROBE_WAIT_S", "0.25"))
    answer = None
    for attempt in range(tries):
        logcat = adb("-s", addr, "logcat", "-d", "-v", "raw", "-s", f"{PROBE_TAG}:I").stdout
        answer = parse_probe(logcat, nonce)
        if answer is not None:
            break
        if attempt + 1 < tries:
            time.sleep(wait)
    if answer is None:
        raise ToolError(f"no answer from the app's probe (logcat tag {PROBE_TAG}): is the app up to date?")
    shipped = read_abis(abis_file())
    report = {"address": addr, "abilist": abilist, "primaryCpuAbi": primary, "app": answer}
    problems = []
    expected = next((abi for abi in abilist if abi in shipped), None)
    if expected is None:
        problems.append(f"the box supports none of the shipped ABIs ({', '.join(shipped)})")
    elif primary != expected:
        problems.append(f"primaryCpuAbi is {primary}, expected {expected} (first shipped ABI the box supports)")
    if answer.get("nativeAbi") != primary:
        problems.append(f"the app loaded {answer.get('nativeAbi')} native code, primaryCpuAbi is {primary}")
    report["problems"] = problems
    reports = build_dir() / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    text = json.dumps(report, indent=2, sort_keys=True) + "\n"
    (reports / "device-probe.json").write_text(text, encoding="utf-8", newline="\n")
    print(text, end="")
    for problem in problems:
        print(f"PROBLEM: {problem}", file=sys.stderr)
    return 1 if problems else 0


# --- Checklist ----------------------------------------------------------------------------------------------

def read_checklist(path: Path) -> list[tuple[str, str, list[str]]]:
    """Items as (id, question, steps). An item line is "id | question"; the indented lines under it are the steps
    that say how to check it, printed before its question."""
    items: list[tuple[str, str, list[str]]] = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        if line[0] in " \t":
            if not items:
                raise ToolError(f"{path}: steps before any item {line!r}", 2)
            items[-1][2].append(line.strip())
            continue
        key, sep, text = line.partition("|")
        if not sep or not key.strip() or not text.strip():
            raise ToolError(f"{path}: malformed line {line!r}", 2)
        items.append((key.strip(), text.strip(), []))
    keys = [key for key, _, _ in items]
    if len(set(keys)) != len(keys):
        raise ToolError(f"{path}: duplicate item id", 2)
    return items


def report_time() -> str:
    """UTC time of the run; SOURCE_DATE_EPOCH freezes it (the tests never read the wall clock)."""
    epoch = os.environ.get("SOURCE_DATE_EPOCH")
    moment = (datetime.datetime.fromtimestamp(int(epoch), datetime.timezone.utc) if epoch
              else datetime.datetime.now(datetime.timezone.utc))
    return moment.strftime("%Y-%m-%dT%H:%M:%SZ")


def next_report(reports: Path) -> Path:
    numbers = [int(m.group(1)) for p in reports.glob("device-checklist-*.txt")
               if (m := re.fullmatch(r"device-checklist-(\d+)\.txt", p.name))]
    return reports / f"device-checklist-{max(numbers, default=0) + 1}.txt"


def ask(question: str) -> bool:
    while True:
        print(f"{question} [y/n] ", end="", flush=True)
        line = sys.stdin.readline()
        if not line:
            raise ToolError("checklist interrupted: no report written", 1)
        answer = line.strip().lower()
        if answer in ("y", "yes"):
            return True
        if answer in ("n", "no"):
            return False
        print("Answer y or n.")


def cmd_checklist(_: argparse.Namespace) -> int:
    items = read_checklist(repo_path("AIRCAST_CHECKLIST_FILE", SCRIPT_DIR / "checklist.txt"))
    device = os.environ.get("SHIELD_ADDR", "").strip() or "(SHIELD_ADDR not set)"
    results = []
    for index, (key, text, steps) in enumerate(items, 1):
        print(f"\n[{index}/{len(items)}] {key}")
        for step in steps:
            print(f"  {step}")
        results.append((key, text, ask(text)))
    passed = sum(1 for _, _, ok in results if ok)
    lines = ["Moonie AirCast device checklist", f"date: {report_time()}", f"device: {device}",
             f"result: {passed}/{len(results)} passed", ""]
    lines += [f"{'PASS' if ok else 'FAIL'} {key}: {text}" for key, text, ok in results]
    reports = build_dir() / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    path = next_report(reports)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{passed}/{len(results)} passed. Report: {path.relative_to(build_dir().parent)}")
    return 0 if passed == len(results) else 1


# --- APK check ----------------------------------------------------------------------------------------------

ET_DYN = 3


def elf_info(data: bytes) -> tuple[int, int, list[int], list[str]]:
    """Returns (class, machine, alignment of each PT_LOAD segment, DT_NEEDED names) of a little-endian ELF
    shared object."""
    if len(data) < 52 or data[:4] != b"\x7fELF":
        raise ValueError("not an ELF file")
    elf_class, endian = data[4], data[5]
    if endian != 1:
        raise ValueError("not little-endian")
    elf_type, machine = struct.unpack_from("<HH", data, 16)
    if elf_type != ET_DYN:
        raise ValueError(f"ELF type {elf_type} is not a shared library (ET_DYN {ET_DYN})")
    if elf_class == 2:
        if len(data) < 64:
            raise ValueError("truncated ELF header")
        phoff = struct.unpack_from("<Q", data, 32)[0]
        phentsize, phnum = struct.unpack_from("<HH", data, 54)
        # p_offset, p_vaddr, p_filesz, p_align; one dynamic entry is (d_tag, d_val).
        word, offs, dyn_fmt = "<Q", (8, 16, 32, 48), "<qQ"
    elif elf_class == 1:
        phoff = struct.unpack_from("<I", data, 28)[0]
        phentsize, phnum = struct.unpack_from("<HH", data, 42)
        word, offs, dyn_fmt = "<I", (4, 8, 16, 28), "<iI"
    else:
        raise ValueError(f"unknown ELF class {elf_class}")
    if phentsize < offs[3] + struct.calcsize(word):
        raise ValueError("truncated program headers")
    loads: list[tuple[int, int, int]] = []  # (p_vaddr, p_offset, p_filesz)
    aligns = []
    dynamic = None
    for i in range(phnum):
        base = phoff + i * phentsize
        if base + phentsize > len(data):
            raise ValueError("truncated program headers")
        p_type = struct.unpack_from("<I", data, base)[0]
        p_offset, p_vaddr, p_filesz, p_align = (struct.unpack_from(word, data, base + o)[0] for o in offs)
        if p_type == 1:  # PT_LOAD
            aligns.append(p_align)
            loads.append((p_vaddr, p_offset, p_filesz))
        elif p_type == 2:  # PT_DYNAMIC
            dynamic = (p_offset, p_filesz)
    if not aligns:
        raise ValueError("no PT_LOAD segment")
    return elf_class, machine, aligns, needed_libraries(data, dynamic, loads, dyn_fmt)


def needed_libraries(data: bytes, dynamic: tuple[int, int] | None, loads: list[tuple[int, int, int]],
                     dyn_fmt: str) -> list[str]:
    """The DT_NEEDED names of the PT_DYNAMIC segment at dynamic (file offset, size); [] when there is none."""
    if dynamic is None:
        return []
    offset, size = dynamic
    entry = struct.calcsize(dyn_fmt)
    if offset + size > len(data):
        raise ValueError("truncated dynamic section")
    needed, strtab, strsz = [], None, None
    for pos in range(offset, offset + size - entry + 1, entry):
        tag, value = struct.unpack_from(dyn_fmt, data, pos)
        if tag == 0:  # DT_NULL
            break
        if tag == 1:  # DT_NEEDED
            needed.append(value)
        elif tag == 5:  # DT_STRTAB (an address)
            strtab = value
        elif tag == 10:  # DT_STRSZ
            strsz = value
    if not needed:
        return []
    if strtab is None or strsz is None:
        raise ValueError("dynamic section without a string table")
    table = next((off + strtab - vaddr for vaddr, off, filesz in loads if vaddr <= strtab < vaddr + filesz), None)
    if table is None or table + strsz > len(data):
        raise ValueError("dynamic string table outside the file")
    names = []
    for index in needed:
        if index >= strsz:
            raise ValueError("DT_NEEDED name outside the string table")
        stop = data.find(b"\0", table + index, table + strsz)
        if stop < 0:
            raise ValueError("unterminated DT_NEEDED name")
        names.append(data[table + index:stop].decode("ascii", "replace"))
    return names


def data_offset(apk: Path, info: zipfile.ZipInfo) -> int:
    with apk.open("rb") as handle:
        handle.seek(info.header_offset)
        header = handle.read(30)
    if len(header) < 30 or header[:4] != b"PK\x03\x04":
        raise ValueError("bad local file header")
    name_len, extra_len = struct.unpack_from("<HH", header, 26)
    return info.header_offset + 30 + name_len + extra_len


# What reading a damaged zip entry raises: bad CRC (BadZipFile), broken deflate stream, truncated file.
READ_ERRORS = (zipfile.BadZipFile, zlib.error, EOFError, OSError, NotImplementedError)


def check_apk(apk: Path, abis: list[str]) -> list[str]:
    """Returns the problems found in one APK; empty when it passes."""
    problems = []
    unknown = [abi for abi in abis if abi not in ABI_ELF]
    if unknown:
        return [f"config lists unknown ABI {', '.join(unknown)}"]
    try:
        archive = zipfile.ZipFile(apk)
    except (zipfile.BadZipFile, OSError) as error:
        return [f"not a readable APK: {error}"]
    with archive:
        libs: dict[str, list[zipfile.ZipInfo]] = {}
        for info in archive.infolist():
            parts = info.filename.split("/")
            if len(parts) >= 3 and parts[0] == "lib" and not info.is_dir():
                libs.setdefault(parts[1], []).append(info)
        for abi in sorted(set(libs) - set(abis)):
            problems.append(f"extra ABI lib/{abi}/ (not in config/abis.txt)")
        for abi in abis:
            entries = libs.get(abi, [])
            if not any(info.filename == f"lib/{abi}/{NATIVE_LIB}" for info in entries):
                problems.append(f"missing lib/{abi}/{NATIVE_LIB}")
            want_class, want_machine = ABI_ELF[abi]
            page = PAGE_16K if abi in ABIS_16K else PAGE_4K
            for info in entries:
                if not info.filename.endswith(".so"):
                    continue
                try:
                    elf_class, machine, aligns, needed = elf_info(archive.read(info))
                except (ValueError, struct.error) + READ_ERRORS as error:
                    problems.append(f"{info.filename}: {error}")
                    continue
                if (elf_class, machine) != (want_class, want_machine):
                    problems.append(f"{info.filename}: ELF class {elf_class} machine {machine}, "
                                    f"expected class {want_class} machine {want_machine} for {abi}")
                for name in needed:
                    if name not in SYSTEM_LIBS:
                        problems.append(f"{info.filename}: needs {name}, not an allowed Android system library")
                bad = sorted({a for a in aligns if a < page or a & (a - 1)})
                if bad:
                    problems.append(f"{info.filename}: LOAD segment alignment {bad}, needs {page} or more")
                if info.compress_type == zipfile.ZIP_STORED:
                    try:
                        offset = data_offset(apk, info)
                    except (ValueError, OSError) as error:
                        problems.append(f"{info.filename}: {error}")
                        continue
                    if offset % page:
                        problems.append(f"{info.filename}: stored at offset {offset}, not {page}-aligned "
                                        "in the zip")
    return problems


def cmd_apk_check(args: argparse.Namespace) -> int:
    abis = read_abis(abis_file())
    failed = False
    for apk in find_apks(args.apks):
        problems = check_apk(apk, abis)
        if problems:
            failed = True
            print(f"FAIL {apk.name}")
            for problem in problems:
                print(f"  {problem}")
        else:
            print(f"OK   {apk.name}: {', '.join(abis)}")
    return 1 if failed else 0


# --- Entry point --------------------------------------------------------------------------------------------

def parser() -> argparse.ArgumentParser:
    root = argparse.ArgumentParser(prog="aircast_device", description=__doc__.splitlines()[0])
    sub = root.add_subparsers(dest="command", required=True)
    pair = sub.add_parser("pair", help="pair with the box (Android 11+ wireless debugging code)")
    pair.add_argument("address", help="pairing port, or host:port, shown on the TV")
    pair.add_argument("code", help="the 6-digit pairing code shown on the TV")
    pair.set_defaults(run=cmd_pair)
    sub.add_parser("connect", help="connect to SHIELD_ADDR").set_defaults(run=cmd_connect)
    sub.add_parser("disconnect", help="disconnect from SHIELD_ADDR").set_defaults(run=cmd_disconnect)
    install = sub.add_parser("install", help="install the APK from build/out")
    install.add_argument("apk", nargs="?", help="APK path (default: the one APK in build/out)")
    install.set_defaults(run=cmd_install)
    reinstall = sub.add_parser("reinstall", help="back up the app's files, uninstall, install, restore, grant")
    reinstall.add_argument("apk", nargs="?", help="APK path (default: the one APK in build/out)")
    reinstall.set_defaults(run=cmd_reinstall)
    sub.add_parser("start", help="open the app (starts the receiver)").set_defaults(run=cmd_start)
    level = sub.add_parser("log-level", help=f"set {LOG_LEVEL_PROP} and restart the receiver")
    level.add_argument("level", help="error, warn, info, debug or off")
    level.set_defaults(run=cmd_log_level)
    logs = sub.add_parser("logs", help="follow the app's logcat tags")
    logs.add_argument("--dump", action="store_true", help="print the current log and exit")
    logs.set_defaults(run=cmd_logs)
    sub.add_parser("grant", help="allow display over other apps").set_defaults(run=cmd_grant)
    sub.add_parser("probe", help="report the box ABIs and the app's probe answer").set_defaults(run=cmd_probe)
    sub.add_parser("checklist", help="answer the device checklist").set_defaults(run=cmd_checklist)
    check = sub.add_parser("apk-check", help="check the native libraries in the APKs")
    check.add_argument("apks", nargs="*", help="APK paths (default: build/out/*.apk)")
    check.set_defaults(run=cmd_apk_check)
    return root


def main(argv: list[str] | None = None) -> int:
    args = parser().parse_args(argv)
    try:
        return args.run(args)
    except ToolError as error:
        print(f"error: {error}", file=sys.stderr)
        return error.code


if __name__ == "__main__":
    sys.exit(main())
