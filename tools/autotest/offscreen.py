# SPDX-License-Identifier: GPL-3.0-or-later
"""offscreen.py <pid> [x]: moves the game's window off the monitor (x=4000 by default), so a
 test run doesn't cover the desktop and its frames can still be captured."""
import ctypes, sys
from ctypes import wintypes as w
u = ctypes.windll.user32
u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
pid = int(sys.argv[1]); x = int(sys.argv[2]) if len(sys.argv) > 2 else 4000
cw = int(sys.argv[3]) if len(sys.argv) > 3 else 1920; ch = int(sys.argv[4]) if len(sys.argv) > 4 else 1080
found = []
@ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
def cb(h, l):
    p = w.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p))
    if p.value == pid and u.IsWindowVisible(h): found.append(h)
    return True
u.EnumWindows(cb, 0)
for h in found:
    style = u.GetWindowLongW(h, -16); ex = u.GetWindowLongW(h, -20)
    r = w.RECT(0, 0, cw, ch); u.AdjustWindowRectEx(ctypes.byref(r), style, False, ex)
    u.SetWindowPos(h, None, x, 100, r.right - r.left, r.bottom - r.top, 0x0004 | 0x0010)  # NOZORDER|NOACTIVATE
    c = w.RECT(); u.GetClientRect(h, ctypes.byref(c)); print(h, "client", c.right, c.bottom)
