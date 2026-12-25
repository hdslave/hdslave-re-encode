#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Adds up a profile of tools/qemu-count.c by function: profile.py NM_OUTPUT PROFILE [CALLS]"""
import bisect
import sys

names = []
for line in open(sys.argv[1]):
    part = line.split(None, 2)
    if len(part) == 3 and part[1] in "tTwW":
        names.append((int(part[0], 16) & ~1, part[2].strip()))
names.sort()
starts = [a for a, _ in names]
total, by = 0, {}
for line in open(sys.argv[2]):
    pc, n = line.split()
    pc, n = int(pc, 16), int(n)
    i = bisect.bisect_right(starts, pc) - 1
    name = names[i][1] if pc and i >= 0 else "(libraries)"
    by[name] = by.get(name, 0) + n
    total += n
calls = float(sys.argv[3]) if len(sys.argv) > 3 else 0
for name, n in sorted(by.items(), key=lambda x: -x[1])[:22]:
    each = f"{n / calls:9.0f}" if calls else ""
    print(f"{100 * n / total:5.1f} % {each}  {name[:110]}")
