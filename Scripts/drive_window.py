#!/usr/bin/env python3
"""Drive the windowed editor (or any window of one process) with real mouse and keyboard input.

Windows only. The headless UI harness feeds ImGui events to the editor's UI code, but starts from the
state a test sets up; bugs a person reports from the window (a popup still open, a press that selects,
a drag across panels) are checked here, from their own steps:

    build/windows-msvc/bin/Release/Melaphyre-Editor --project build/ui-sample/Demo
    python Scripts/melaphyre.py call editor.screenshot path=Screenshots/ui.png returnData=false --project build/ui-sample/Demo --no-start
    python Scripts/drive_window.py --project build/ui-sample/Demo "click 82 278" "drag 265 540 800 310"

Coordinates are pixels of the window's client area, which are the pixels of `editor.screenshot`. Each
argument is one step (several may share an argument, separated by `|`):

    info                 print the window's size, place and whether it is in front
    place X Y            move the window (screen pixels)
    m X Y [N]            move the cursor there in N steps (default 1), 25 ms apart
    d / u                left button down / up;  rd / ru  the right button
    click X Y            move there and click;  rclick X Y  with the right button
    dclick X Y           move there and double-click
    drag X1 Y1 X2 Y2     press at the first point, move to the second in 30 steps, release
    w MS                 wait
    k NAME               press and release a key: ENTER, ESCAPE, TAB, DELETE, BACKSPACE, SPACE, F2, F5,
                         LEFT, RIGHT, UP, DOWN, CTRL, SHIFT, ALT, or one letter or digit
    kd NAME / ku NAME    hold a key / let it go (modifiers for clicks and drops)
    t TEXT               type text

The real cursor moves, and the input goes to whatever is under it, so every press is refused (exit
code 2, everything held is released) unless the process's window is in front and, for the mouse, under
the cursor. Buttons and keys still held when the steps end are released, unless --keep-held is given
(to capture a drag in flight with `editor.screenshot` and finish it with a second call that starts
with `u`). Use a copy of a project: the steps edit it like a person would.
"""

from __future__ import annotations

import argparse
import json
import pathlib
import sys
import time

EXIT_REFUSED = 2
EXIT_NO_WINDOW = 3
EXIT_USAGE = 4

MOUSE_MOVE = 0x0001
MOUSE_LEFT_DOWN = 0x0002
MOUSE_LEFT_UP = 0x0004
MOUSE_RIGHT_DOWN = 0x0008
MOUSE_RIGHT_UP = 0x0010
KEY_UP = 0x0002
KEY_UNICODE = 0x0004

KEYS = {
    "ENTER": 0x0D,
    "ESCAPE": 0x1B,
    "TAB": 0x09,
    "DELETE": 0x2E,
    "BACKSPACE": 0x08,
    "SPACE": 0x20,
    "F2": 0x71,
    "F5": 0x74,
    "LEFT": 0x25,
    "UP": 0x26,
    "RIGHT": 0x27,
    "DOWN": 0x28,
    "CTRL": 0x11,
    "SHIFT": 0x10,
    "ALT": 0x12,
}


class Refused(Exception):
    pass


class StepError(Exception):
    pass


def key_code(name: str) -> int:
    upper = name.upper()
    if upper in KEYS:
        return KEYS[upper]
    if len(upper) == 1 and (upper.isascii() and upper.isalnum()):
        return ord(upper)
    raise StepError(f"unknown key '{name}'")


class Window:
    """The main window of a process, and input sent to it through SendInput."""

    def __init__(self, process_id: int):
        import ctypes
        from ctypes import wintypes

        self._ctypes = ctypes
        self._wintypes = wintypes
        self._user32 = ctypes.WinDLL("user32", use_last_error=True)
        # Client pixels must be physical pixels, as in the editor's screenshots.
        self._user32.SetProcessDPIAware()
        self._process_id = process_id

        class MouseInput(ctypes.Structure):
            _fields_ = [
                ("dx", wintypes.LONG),
                ("dy", wintypes.LONG),
                ("mouseData", wintypes.DWORD),
                ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD),
                ("dwExtraInfo", ctypes.c_size_t),
            ]

        class KeyboardInput(ctypes.Structure):
            _fields_ = [
                ("wVk", wintypes.WORD),
                ("wScan", wintypes.WORD),
                ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD),
                ("dwExtraInfo", ctypes.c_size_t),
            ]

        class InputUnion(ctypes.Union):
            _fields_ = [("mi", MouseInput), ("ki", KeyboardInput)]

        class Input(ctypes.Structure):
            _fields_ = [("type", wintypes.DWORD), ("union", InputUnion)]

        self._Input = Input
        self._user32.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(Input), ctypes.c_int]
        self._user32.SendInput.restype = wintypes.UINT
        self._user32.GetForegroundWindow.restype = wintypes.HWND
        self._user32.WindowFromPoint.argtypes = [wintypes.POINT]
        self._user32.GetCursorPos.argtypes = [ctypes.POINTER(wintypes.POINT)]
        self._user32.WindowFromPoint.restype = wintypes.HWND
        self._user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        self._user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
        self._user32.ScreenToClient.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
        self._user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
        self._user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
        self._user32.IsWindowVisible.argtypes = [wintypes.HWND]
        self._user32.IsIconic.argtypes = [wintypes.HWND]
        self._user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        self._user32.SetForegroundWindow.argtypes = [wintypes.HWND]
        self._user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT]

        self._handle = self._find_window()
        self._held_buttons: set[int] = set()
        self._held_keys: set[int] = set()
        # Moves start where the cursor is.
        self._position = (0, 0)
        if self._handle is not None:
            cursor = wintypes.POINT()
            self._user32.GetCursorPos(ctypes.byref(cursor))
            self._user32.ScreenToClient(self._handle, ctypes.byref(cursor))
            self._position = (cursor.x, cursor.y)

    def _process_of(self, handle) -> int:
        process_id = self._wintypes.DWORD(0)
        self._user32.GetWindowThreadProcessId(handle, self._ctypes.byref(process_id))
        return process_id.value

    def _client_size(self, handle) -> tuple[int, int]:
        rect = self._wintypes.RECT()
        self._user32.GetClientRect(handle, self._ctypes.byref(rect))
        return rect.right, rect.bottom

    def _find_window(self):
        # The visible top-level window of the process with the largest client area (GLFW also makes a
        # hidden helper window).
        found = []
        callback_type = self._ctypes.WINFUNCTYPE(self._wintypes.BOOL, self._wintypes.HWND, self._wintypes.LPARAM)

        def visit(handle, _):
            if self._process_of(handle) == self._process_id and self._user32.IsWindowVisible(handle):
                found.append(handle)
            return True

        self._user32.EnumWindows.argtypes = [callback_type, self._wintypes.LPARAM]
        self._user32.EnumWindows(callback_type(visit), 0)
        if not found:
            return None
        return max(found, key=lambda handle: self._client_size(handle)[0] * self._client_size(handle)[1])

    def exists(self) -> bool:
        return self._handle is not None

    def _send(self, entry) -> None:
        self._user32.SendInput(1, self._ctypes.byref(entry), self._ctypes.sizeof(self._Input))

    def _mouse(self, flags: int) -> None:
        entry = self._Input()
        entry.type = 0
        entry.union.mi.dwFlags = flags
        self._send(entry)

    def _key(self, code: int, up: bool) -> None:
        entry = self._Input()
        entry.type = 1
        entry.union.ki.wVk = code
        entry.union.ki.dwFlags = KEY_UP if up else 0
        self._send(entry)

    def _in_front(self) -> bool:
        return self._process_of(self._user32.GetForegroundWindow()) == self._process_id

    def _under_cursor(self) -> bool:
        point = self._wintypes.POINT()
        self._user32.GetCursorPos(self._ctypes.byref(point))
        return self._process_of(self._user32.WindowFromPoint(point)) == self._process_id

    def bring_to_front(self) -> None:
        if self._user32.IsIconic(self._handle):
            self._user32.ShowWindow(self._handle, 9)
        if self._in_front():
            return
        # Windows lets a process take the foreground after it received input: a tap of Alt.
        self._key(KEYS["ALT"], False)
        self._key(KEYS["ALT"], True)
        self._user32.SetForegroundWindow(self._handle)
        time.sleep(0.3)

    def release_all(self) -> None:
        for flags in sorted(self._held_buttons):
            self._mouse(flags)
        for code in sorted(self._held_keys):
            self._key(code, True)
        self._held_buttons.clear()
        self._held_keys.clear()

    def info(self) -> str:
        width, height = self._client_size(self._handle)
        origin = self._wintypes.POINT(0, 0)
        self._user32.ClientToScreen(self._handle, self._ctypes.byref(origin))
        frame = self._wintypes.RECT()
        self._user32.GetWindowRect(self._handle, self._ctypes.byref(frame))
        screen = (self._user32.GetSystemMetrics(0), self._user32.GetSystemMetrics(1))
        return (
            f"client {width}x{height} at screen ({origin.x}, {origin.y}); window ({frame.left}, {frame.top})-({frame.right}, {frame.bottom}); "
            f"screen {screen[0]}x{screen[1]}; in front: {'yes' if self._in_front() else 'no'}"
        )

    def place(self, x: int, y: int) -> None:
        # No size, no order change.
        self._user32.SetWindowPos(self._handle, None, x, y, 0, 0, 0x0001 | 0x0004)
        time.sleep(0.3)

    def move(self, x: int, y: int, steps: int = 1) -> None:
        start = self._position
        for index in range(1, max(steps, 1) + 1):
            t = index / max(steps, 1)
            point = self._wintypes.POINT(round(start[0] + (x - start[0]) * t), round(start[1] + (y - start[1]) * t))
            self._user32.ClientToScreen(self._handle, self._ctypes.byref(point))
            self._user32.SetCursorPos(point.x, point.y)
            # A relative move of nothing, so the window also gets a mouse-move message.
            self._mouse(MOUSE_MOVE)
            time.sleep(0.025)
        self._position = (x, y)

    def button(self, down_flags: int, up_flags: int, down: bool) -> None:
        if down:
            if not (self._in_front() and self._under_cursor()):
                raise Refused("the window is not in front or not under the cursor")
            self._mouse(down_flags)
            self._held_buttons.add(up_flags)
        else:
            self._mouse(up_flags)
            self._held_buttons.discard(up_flags)
        time.sleep(0.06)

    def key(self, code: int, down: bool) -> None:
        if down:
            if not self._in_front():
                raise Refused("the window is not in front")
            self._key(code, False)
            self._held_keys.add(code)
        else:
            self._key(code, True)
            self._held_keys.discard(code)
        time.sleep(0.05)

    def type_text(self, text: str) -> None:
        if not self._in_front():
            raise Refused("the window is not in front")
        # One key event pair per UTF-16 code unit (characters outside the BMP are two).
        encoded = text.encode("utf-16-le")
        for offset in range(0, len(encoded), 2):
            unit = int.from_bytes(encoded[offset : offset + 2], "little")
            for up in (False, True):
                entry = self._Input()
                entry.type = 1
                entry.union.ki.wScan = unit
                entry.union.ki.dwFlags = KEY_UNICODE | (KEY_UP if up else 0)
                self._send(entry)
            time.sleep(0.03)


def numbers(arguments: list[str], count: int, step: str, optional: int = 0) -> list[int]:
    if not count <= len(arguments) <= count + optional:
        raise StepError(f"'{step}' takes {count} number(s)" + (f" and up to {optional} more" if optional else ""))
    try:
        return [int(argument) for argument in arguments]
    except ValueError as error:
        raise StepError(f"'{step}': {error}") from error


def run_step(window: Window, step: str) -> None:
    name, _, rest = step.partition(" ")
    arguments = rest.split()
    if name == "info":
        print(window.info())
    elif name == "place":
        x, y = numbers(arguments, 2, step)
        window.place(x, y)
    elif name == "m":
        values = numbers(arguments, 2, step, optional=1)
        window.move(values[0], values[1], values[2] if len(values) > 2 else 1)
    elif name in ("d", "u"):
        window.button(MOUSE_LEFT_DOWN, MOUSE_LEFT_UP, name == "d")
    elif name in ("rd", "ru"):
        window.button(MOUSE_RIGHT_DOWN, MOUSE_RIGHT_UP, name == "rd")
    elif name in ("click", "rclick"):
        x, y = numbers(arguments, 2, step)
        flags = (MOUSE_LEFT_DOWN, MOUSE_LEFT_UP) if name == "click" else (MOUSE_RIGHT_DOWN, MOUSE_RIGHT_UP)
        window.move(x, y, 6)
        time.sleep(0.2)
        window.button(flags[0], flags[1], True)
        window.button(flags[0], flags[1], False)
        time.sleep(0.4)
    elif name == "dclick":
        x, y = numbers(arguments, 2, step)
        window.move(x, y, 6)
        time.sleep(0.2)
        # The second press comes 120 ms after the first: inside every double-click time.
        for _ in range(2):
            window.button(MOUSE_LEFT_DOWN, MOUSE_LEFT_UP, True)
            window.button(MOUSE_LEFT_DOWN, MOUSE_LEFT_UP, False)
        time.sleep(0.4)
    elif name == "drag":
        x1, y1, x2, y2 = numbers(arguments, 4, step)
        window.move(x1, y1, 6)
        time.sleep(0.2)
        window.button(MOUSE_LEFT_DOWN, MOUSE_LEFT_UP, True)
        time.sleep(0.1)
        window.move(x2, y2, 30)
        time.sleep(0.5)
        window.button(MOUSE_LEFT_DOWN, MOUSE_LEFT_UP, False)
        time.sleep(0.4)
    elif name == "w":
        (milliseconds,) = numbers(arguments, 1, step)
        time.sleep(max(milliseconds, 0) / 1000.0)
    elif name == "k":
        code = key_code(rest.strip())
        window.key(code, True)
        window.key(code, False)
    elif name in ("kd", "ku"):
        window.key(key_code(rest.strip()), name == "kd")
    elif name == "t":
        window.type_text(rest)
    else:
        raise StepError(f"unknown step '{step}'")


def read_process_id(project: pathlib.Path) -> int:
    folder = project.parent if project.is_file() else project
    session = folder / "Library" / "EditorSession.json"
    try:
        return int(json.loads(session.read_text(encoding="utf-8"))["pid"])
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise StepError(f"no running editor for '{folder}' ({session}: {error})") from error


def main() -> int:
    parser = argparse.ArgumentParser(description="Drive a window with real mouse and keyboard input (Windows).", epilog="Steps: see the top of this file.")
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--project", type=pathlib.Path, help="the project a windowed editor has open (its Library/EditorSession.json names the process)")
    target.add_argument("--pid", type=int, help="the process whose window to drive")
    parser.add_argument("--keep-held", action="store_true", help="leave buttons and keys held when the steps end")
    parser.add_argument("steps", nargs="+", help="steps, one per argument or separated by '|'")
    options = parser.parse_args()

    if sys.platform != "win32":
        print("drive_window: Windows only", file=sys.stderr)
        return EXIT_USAGE
    try:
        window = Window(options.pid if options.pid is not None else read_process_id(options.project))
    except StepError as error:
        print(f"drive_window: {error}", file=sys.stderr)
        return EXIT_NO_WINDOW
    if not window.exists():
        print("drive_window: the process has no visible window", file=sys.stderr)
        return EXIT_NO_WINDOW

    steps = [step.strip() for argument in options.steps for step in argument.split("|") if step.strip()]
    window.bring_to_front()
    try:
        for step in steps:
            run_step(window, step)
    except Refused as error:
        window.release_all()
        print(f"drive_window: refused: {error}", file=sys.stderr)
        return EXIT_REFUSED
    except StepError as error:
        window.release_all()
        print(f"drive_window: {error}", file=sys.stderr)
        return EXIT_USAGE
    except KeyboardInterrupt:
        window.release_all()
        return 130
    if not options.keep_held:
        window.release_all()
    return 0


if __name__ == "__main__":
    sys.exit(main())
