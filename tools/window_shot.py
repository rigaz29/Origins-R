#!/usr/bin/env python3
"""Pictures of the running port's window, that window alone, for looking at a run from a script.

    python tools/window_shot.py <folder> [seconds ...]     default: one, now

Waits until each of the given seconds after its start, and writes <folder>/shot-<seconds>.png. With two copies running, SHOT_TITLE names
the one to look at by a part of its window title, or SHOT_PID by its process id (origins.py run prints it). Pictures of the game stay out of the repository (scripts/check_repo.py).
"""
import ctypes
import os
import struct
import sys
import time
import zlib
from ctypes import wintypes

u, g, k = ctypes.windll.user32, ctypes.windll.gdi32, ctypes.windll.kernel32
for f, r in ((u.GetDC, wintypes.HDC), (g.CreateCompatibleDC, wintypes.HDC), (g.CreateCompatibleBitmap, wintypes.HBITMAP),
             (g.SelectObject, wintypes.HGDIOBJ), (k.OpenProcess, wintypes.HANDLE)):
    f.restype = r
u.GetDC.argtypes = [wintypes.HWND]
u.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
g.CreateCompatibleDC.argtypes = g.DeleteDC.argtypes = [wintypes.HDC]
g.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
g.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
g.DeleteObject.argtypes = [wintypes.HGDIOBJ]
g.GetDIBits.argtypes = [wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT, ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]
u.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]


def port_window():
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(hwnd, _):
        pid = wintypes.DWORD()
        u.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        h = k.OpenProcess(0x1000, False, pid.value)
        if h:
            buf, n = ctypes.create_unicode_buffer(1024), wintypes.DWORD(1024)
            if u.IsWindowVisible(hwnd) and k.QueryFullProcessImageNameW(wintypes.HANDLE(h), 0, buf, ctypes.byref(n)) and \
                    os.path.basename(buf.value).lower() == "origins-r.exe":
                r = wintypes.RECT()
                u.GetClientRect(hwnd, ctypes.byref(r))
                name = ctypes.create_unicode_buffer(256)
                u.GetWindowTextW(hwnd, name, 256)
                if r.right > 200 and os.environ.get("SHOT_TITLE", "") in name.value and \
                        os.environ.get("SHOT_PID", str(pid.value)) == str(pid.value):
                    found.append((hwnd, r.right, r.bottom))
            k.CloseHandle(wintypes.HANDLE(h))
        return True
    u.EnumWindows(each, 0)
    return found[0] if found else None


def shot(path):
    w = port_window()
    if not w:
        return "no window"
    hwnd, cx, cy = w
    screen = u.GetDC(None)
    dc, bmp = g.CreateCompatibleDC(screen), g.CreateCompatibleBitmap(screen, cx, cy)
    old = g.SelectObject(dc, bmp)
    u.PrintWindow(hwnd, dc, 3)                      # PW_CLIENTONLY | PW_RENDERFULLCONTENT
    g.SelectObject(dc, old)
    head = ctypes.create_string_buffer(struct.pack("<IiiHHIIiiII", 40, cx, -cy, 1, 32, 0, 0, 0, 0, 0, 0))
    raw = ctypes.create_string_buffer(cx * cy * 4)
    g.GetDIBits(dc, bmp, 0, cy, raw, head, 0)
    g.DeleteObject(bmp)
    g.DeleteDC(dc)
    u.ReleaseDC(None, screen)
    b = raw.raw
    rgb = bytearray(cx * cy * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = b[2::4], b[1::4], b[0::4]
    rows = b"".join(b"\0" + rgb[y * cx * 3:(y + 1) * cx * 3] for y in range(cy))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", cx, cy, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows, 3)) + chunk(b"IEND", b""))
    return "%dx%d" % (cx, cy)


if __name__ == "__main__":
    try:
        u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except Exception:
        pass
    t0 = time.monotonic()
    os.makedirs(sys.argv[1], exist_ok=True)
    for s in [float(x) for x in sys.argv[2:]] or [0.0]:
        time.sleep(max(0, t0 + s - time.monotonic()))
        p = os.path.join(sys.argv[1], "shot-%g.png" % s)
        print(p, shot(p))
