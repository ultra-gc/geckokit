"""Runs a disc with a test script in Felk's Dolphin with Python scripting, for a game's automated tests."""
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

from PIL import Image

TAIL = 16384       # bytes at the end of a script log that hold its last heartbeat
QUIET_LIMIT = 30   # seconds without a heartbeat before the game or the script counts as stuck; generous, since many
                   # Dolphins starting at once can take a while
# Dolphins a game's tests run at once. One keeps about one and a half cores busy, its CPU thread a whole one: six on
# ten cores.
AT_ONCE = max(1, os.cpu_count() * 3 // 5)
SCRIPTING = Path(os.environ["GECKOKIT_TOOLS"]) / "dolphin-scripting" / (
    "DolphinQt.app/Contents/MacOS/DolphinQt" if sys.platform == "darwin" else "Dolphin.exe")

if sys.platform == "win32":
    import ctypes
    from ctypes import wintypes

    class StartupInfo(ctypes.Structure):
        _fields_ = [("cb", wintypes.DWORD), ("reserved", wintypes.LPWSTR), ("desktop", wintypes.LPWSTR),
                    ("title", wintypes.LPWSTR), ("rest", wintypes.DWORD * 8), ("show", wintypes.WORD),
                    ("reserved2", wintypes.WORD), ("reserved3", ctypes.c_void_p), ("handles", wintypes.HANDLE * 3)]

    class ProcessInfo(ctypes.Structure):
        _fields_ = [("process", wintypes.HANDLE), ("thread", wintypes.HANDLE), ("pid", wintypes.DWORD),
                    ("tid", wintypes.DWORD)]

    class Started:
        """The part of a Popen the tests use, for a process CreateProcessW started."""

        def __init__(self, info):
            self.handle, self.pid, self.returncode = info.process, info.pid, None
            KERNEL.CloseHandle(info.thread)

        def poll(self):
            code = wintypes.DWORD()
            if self.returncode is None and KERNEL.WaitForSingleObject(self.handle, 0) == 0:
                KERNEL.GetExitCodeProcess(self.handle, ctypes.byref(code))
                self.returncode = code.value
            return self.returncode

        def wait(self):
            KERNEL.WaitForSingleObject(self.handle, 0xFFFFFFFF)
            return self.poll()

        def kill(self):
            if self.poll() is None:
                KERNEL.TerminateProcess(self.handle, 1)

    KERNEL = ctypes.WinDLL("kernel32", use_last_error=True)
    KERNEL.CreateProcessW.argtypes = [wintypes.LPCWSTR, wintypes.LPWSTR, ctypes.c_void_p, ctypes.c_void_p,
                                      wintypes.BOOL, wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR,
                                      ctypes.POINTER(StartupInfo), ctypes.POINTER(ProcessInfo)]
    KERNEL.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    KERNEL.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    KERNEL.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    KERNEL.CloseHandle.argtypes = [wintypes.HANDLE]
    USER = ctypes.WinDLL("user32", use_last_error=True)
    USER.CreateDesktopW.restype = wintypes.HANDLE
    DESKTOP = None


def background(command, env):
    """Starts a Dolphin that doesn't get in the way of other work. On Windows it runs on a hidden desktop, since its
    windows come back and take the focus when a game restarts or asks something. On the Mac the scripting build is a
    background app already."""
    global DESKTOP
    if sys.platform != "win32":
        return subprocess.Popen(command, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    # Kept open while this process runs, or the desktop closes along with its last Dolphin
    DESKTOP = DESKTOP or USER.CreateDesktopW("geckokit", None, None, 0, 0x10000000, None)    # GENERIC_ALL
    if not DESKTOP:
        raise ctypes.WinError(ctypes.get_last_error())
    startup, info = StartupInfo(cb=ctypes.sizeof(StartupInfo), desktop="WinSta0\\geckokit"), ProcessInfo()
    block = "".join(f"{key}={value}\0" for key, value in env.items()) + "\0"
    if not KERNEL.CreateProcessW(None, subprocess.list2cmdline(command), None, None, False, 0x400, block, None,
                                 ctypes.byref(startup), ctypes.byref(info)):      # CREATE_UNICODE_ENVIRONMENT
        raise ctypes.WinError(ctypes.get_last_error())
    return Started(info)


def user_folder(user, pads, dump_audio=False, card=True, speed=0, every_frame=False, game_ini=None, core="", sd=None,
                wii_sd=None):
    """A new user folder: no prompts or sound, a log of OS reports and opened files. every_frame runs on one thread, so
    a screenshot shows the frame it was requested for. sd: an image for an SD card in slot B (added by
    dolphin-scripting). wii_sd: a folder Dolphin syncs as the Wii's SD card."""
    (user / "Config").mkdir(parents=True)
    if sd:
        (user / "Load").mkdir()
        shutil.copy(sd, user / "Load" / "GCSD.img")
        core += "SlotB = 14\n"
    if wii_sd:
        core += "WiiSDCardEnableFolderSync = True\n"
    (user / "Config" / "Dolphin.ini").write_text(
        "[Analytics]\nPermissionAsked = True\n[Interface]\nUsePanicHandlers = False\n"
        + (f"[General]\nWiiSDCardSyncFolder = {wii_sd}\n" if wii_sd else "")
        + "[DSP]\nVolume = 0\n" + ("DumpAudio = True\n" if dump_audio else "")
        + f"[Core]\nEmulationSpeed = {speed}\n" + ("" if card else "SlotA = 255\nSlotB = 255\n")
        + ("CPUThread = False\n" if every_frame else "")
        + "".join(f"SIDevice{i} = 6\n" for i in range(pads)) + core)
    (user / "Config" / "Logger.ini").write_text(
        "[Options]\nWriteToFile = True\nVerbosity = 3\n[Logs]\nMASTER = True\nOSREPORT = True\nFileMon = True\n")
    if game_ini:
        (user / "GameSettings").mkdir()
        shutil.copy(game_ini, user / "GameSettings")


def save_of(card, iso, maker=None):
    """(file name, bytes) of a save for the disc's ID in the memory card folder card. Without one the game asks to
    create a save, so another save of the game is copied with that ID (its checksum doesn't cover the ID). maker: the
    maker code the game's saves use instead of the disc's."""
    if not Path(card).is_dir():
        sys.exit(f"no memory card at {card}: play the game once in your own Dolphin and save")
    with open(iso, "rb") as f:
        game_id = f.read(6)
    game_id = game_id[:4] + (maker or game_id[4:])
    saves = sorted((Path(card) / "USA" / "Card A").glob("*.gci"))
    for path in saves:
        if path.read_bytes()[:6] == game_id:
            return path.name, path.read_bytes()
    source = next((path for path in saves if path.read_bytes()[:4] == game_id[:4]), None)
    if not source:
        sys.exit(f"no save of {game_id[:4].decode()} on the memory card at {card}: play the game once in your own "
                 "Dolphin and save")
    name = f"{game_id[4:].decode()}-{game_id[:4].decode()}-{source.name.split('-', 2)[2]}"
    return name, game_id + source.read_bytes()[6:]


def memory_card(card, user, iso, maker=None):
    """Copies the memory card folder card into user, with a save for the disc's ID (save_of)."""
    name, save = save_of(card, iso, maker)
    shutil.copytree(card, user / "GC")
    (user / "GC" / "USA" / "Card A" / name).write_bytes(save)


def start(user, iso, script, plan, log, shots=None):
    """Starts the scripting Dolphin on iso. The script gets its paths in TEST_PLAN, TEST_LOG and TEST_SHOTS, and the
    folder of in_dolphin.py in GECKOKIT_IN_DOLPHIN."""
    env = dict(os.environ, TEST_PLAN=str(plan), TEST_LOG=str(log), GECKOKIT_IN_DOLPHIN=str(Path(__file__).parent),
               **({"TEST_SHOTS": str(shots)} if shots else {}))
    return background([str(SCRIPTING), "-u", str(user), "-b", "-e", str(iso), "--script", str(script)], env)


# Log lines of an invalid read or write, or a GPU read from a bad address (texture or palette), which crash on hardware
CRASHES = ("Invalid read", "Invalid write", "Unknown Pointer", "Invalid range in CopyFrom", "exception at")


def crash(log):
    """The first crash line of CRASHES in the log."""
    text = log.read_text(errors="replace") if log.exists() else ""
    return next((line for line in text.splitlines() if any(sign in line for sign in CRASHES)), None)


def field(log):
    """The last heartbeat of in_dolphin.py in the script's log, from its end; None before the first."""
    try:
        with open(log, "rb") as f:
            f.seek(max(0, f.seek(0, os.SEEK_END) - TAIL))
            found = re.findall(rb"^field (\d+)\r?$", f.read(), re.M)
    except FileNotFoundError:
        return None
    return int(found[-1]) if found else None


def pulse(log):
    """The last heartbeat line near the end of the log: a field, or a frame the script is waiting at (in_dolphin.py)."""
    try:
        with open(log, "rb") as f:
            f.seek(max(0, f.seek(0, os.SEEK_END) - TAIL))
            found = re.findall(rb"^(?:field|wait) \d+\r?$", f.read(), re.M)
    except FileNotFoundError:
        return None
    return found[-1] if found else None


class Heartbeat:
    """The last field of a script log, and whether its heartbeat stopped."""

    def __init__(self, log):
        self.log, self.field, self.beat, self.since = log, None, None, time.time()

    def stuck(self):
        """Reads the log again; true once no new heartbeat came for QUIET_LIMIT seconds."""
        self.field, beat = field(self.log), pulse(self.log)
        if beat != self.beat:
            self.beat, self.since = beat, time.time()
        return time.time() - self.since > QUIET_LIMIT


def stopped(processes, logs):
    """Why a run ended early: a crash in one of the logs or a Dolphin that quit; None while it runs."""
    for log in logs:
        found = crash(log)
        if found:
            return found
    for process in processes:
        if process.poll() is not None:
            return f"Dolphin stopped by itself (code {process.returncode})"
    return None


def pngs(shots):
    for path in shots.glob("*.ppm"):
        Image.open(path).save(path.with_suffix(".png"))
        path.unlink()
