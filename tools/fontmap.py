#!/usr/bin/env python3
"""fontmap.py FONT.ttf [FONT.ttf ...] > strings/font.chars

Writes the characters every one of the given fonts has, as the ranges tools/strings.py checks translations against.
The fonts are the console's own; they are not part of this repository. Needs fontTools.
"""
import sys
from fontTools.ttLib import TTFont

have = None
for path in sys.argv[1:]:
    table = set(c for c in TTFont(path, fontNumber=0).getBestCmap() if 0x20 <= c <= 0xFFFF)
    have = table if have is None else have & table
if not have:
    sys.exit(__doc__)
ranges = []
for c in sorted(have):
    if ranges and c == ranges[-1][1] + 1:
        ranges[-1][1] = c
    else:
        ranges.append([c, c])
print('# The characters the console\'s system fonts draw: one range or character a line, in hex.')
print('# Made by tools/fontmap.py; see docs/TRANSLATING.md for which fonts these are from.')
for a, b in ranges:
    print('%04X' % a if a == b else '%04X-%04X' % (a, b))
