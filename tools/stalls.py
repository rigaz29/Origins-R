#!/usr/bin/env python3
"""stalls.py [log] - the [stall] lines of a log (the newest one by default) with the names of the functions.

The names come from the .map files of the build in build/, so the log has to be from that build."""
import bisect
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load(name):
    out, base = [], 0
    try:
        with open(os.path.join(ROOT, "build", name + ".map"), errors="replace") as f:
            for line in f:
                m = re.match(r"\s*Preferred load address is ([0-9a-f]+)", line)
                if m:
                    base = int(m[1], 16)
                m = re.match(r"\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s", line)
                if m:
                    out.append((int(m[2], 16) - base, m[1]))
    except OSError:
        pass
    return sorted(out)


def main():
    log = sys.argv[1] if len(sys.argv) > 1 else max(glob.glob(os.path.join(ROOT, "logs", "*.log")), key=os.path.getmtime)
    maps = {}

    def name(m):
        mod = os.path.splitext(m[1])[0]
        if mod.lower().startswith("origins"):
            if mod not in maps:
                maps[mod] = load(mod)
            i = bisect.bisect_right(maps[mod], (int(m[2], 16), "\x7f")) - 1
            if i >= 0:
                return " %s+%x" % (maps[mod][i][1], int(m[2], 16) - maps[mod][i][0])
        return m[0]

    print(log)
    with open(log, errors="replace") as f:
        for line in f:
            if line.startswith("[stall]"):
                print(re.sub(r" (\S+)\+([0-9a-f]+)(?=\s|$)", name, line.rstrip()))


if __name__ == "__main__":
    main()
