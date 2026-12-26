"""Helpers for the test scripts that run inside the scripting Dolphin. Felk's Python only has the standard library and
the dolphin module, and ignores PYTHONPATH, so a script imports this from the folder dolphin.start passes:

    sys.path.insert(0, os.environ["GECKOKIT_IN_DOLPHIN"])  # Felk's Python ignores PYTHONPATH
    from in_dolphin import heartbeat, logged, pad, save_shot

Not as geckokit.dolphin.in_dolphin, since that package imports Pillow.
"""
import traceback

HEARTBEAT = 60      # fields between two heartbeats


def pad(buttons):
    """Felk's state of a pad holding these buttons: UP to RIGHT for the stick, C-UP to C-RIGHT for the C-stick, D-UP to
    D-RIGHT (or Up to Right) for the D-pad, STICKX=<x> for the stick that far, START and the others by name."""
    state = {"A": False, "B": False, "X": False, "Y": False, "Z": False, "L": False, "R": False, "Start": False,
             "Up": False, "Down": False, "Left": False, "Right": False, "StickY": 0.0}
    for button in buttons:
        if button.startswith("STICKX="):
            state["StickX"] = float(button[7:])
        elif button in ("DOWN", "UP"):
            state["StickY"] = -1.0 if button == "DOWN" else 1.0     # menus read the stick, not the D-pad
        elif button in ("LEFT", "RIGHT"):
            state["StickX"] = -1.0 if button == "LEFT" else 1.0
        elif button in ("C-LEFT", "C-RIGHT"):
            state["CStickX"] = -1.0 if button == "C-LEFT" else 1.0
        elif button in ("C-DOWN", "C-UP"):
            state["CStickY"] = -1.0 if button == "C-DOWN" else 1.0
        elif button in ("D-UP", "D-DOWN", "D-LEFT", "D-RIGHT"):
            state[button[2:].capitalize()] = True
        elif button == "START":
            state["Start"] = True
        else:
            state[button] = True
    return state


def save_shot(path, width, height, data):
    """A frame from event.on_framedrawn as a PPM, which dolphin.pngs turns into a PNG."""
    with open(path, "wb") as f:
        f.write(b"P6 %d %d 255\n" % (width, height) + data[:width * height * 3])


def heartbeat(log, field):
    """field <n> in the log every HEARTBEAT fields, which dolphin.field reads to see the game go on."""
    if field % HEARTBEAT == 0:
        log.write(f"field {field}\n")


def waiting(log, frame):
    """wait <n> in the log every HEARTBEAT frames while the script waits, so dolphin.Heartbeat knows it's not stuck."""
    if frame % HEARTBEAT == 0:
        log.write(f"wait {frame}\n")


def logged(advance, log, field):
    """advance, writing an exception to the log first; otherwise a script error only shows up as a run that never
    finishes. field is a function, since the script keeps the count."""
    def run():
        try:
            advance()
        except Exception:
            log.write(f"exception at field {field()}\n{traceback.format_exc()}\n")
            raise
    return run
