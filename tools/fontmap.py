#!/usr/bin/env python3
"""fontmap.py FONT [PATCH ...] > strings/font.chars

Writes the characters a console font has, as the ranges tools/strings.py checks translations against. FONT is one
of the console's system fonts (.xtt) or a TrueType font; a PATCH file (.xttp1, .xttp2) adds its characters, as the
console lays it over the font. The fonts are the console's own and are not part of this repository.

A system font file is a four-byte tag, a signature and five numbers (0x118 bytes in all), then a zlib block that
holds the font's tables but for the glyph shapes: the character table among them, as in any TrueType font.
"""
import struct
import sys
import zlib


def tables(data):
    if data[:4] == b'xttf':
        packed, = struct.unpack('>I', data[0x10C:0x110])
        data = zlib.decompress(data[0x118:0x118 + packed])
    count, = struct.unpack('>H', data[4:6])
    found = {}
    for i in range(count):
        tag, _, offset, length = struct.unpack('>4sIII', data[12 + 16 * i:28 + 16 * i])
        found[tag] = data[offset:offset + length]
    return found


def characters(path):
    cmap = tables(open(path, 'rb').read())[b'cmap']
    have = set()
    for i in range(struct.unpack('>H', cmap[2:4])[0]):
        platform, encoding, offset = struct.unpack('>HHI', cmap[4 + 8 * i:12 + 8 * i])
        table = cmap[offset:]
        if struct.unpack('>H', table[:2])[0] != 4 or (platform, encoding) not in ((3, 1), (0, 3)):
            continue
        segments = struct.unpack('>H', table[6:8])[0] // 2
        ends = struct.unpack('>%dH' % segments, table[14:14 + 2 * segments])
        at = 16 + 2 * segments
        starts = struct.unpack('>%dH' % segments, table[at:at + 2 * segments])
        deltas = struct.unpack('>%dH' % segments, table[at + 2 * segments:at + 4 * segments])
        ranges_at = at + 4 * segments
        offsets = struct.unpack('>%dH' % segments, table[ranges_at:ranges_at + 2 * segments])
        for s in range(segments):
            for c in range(starts[s], min(ends[s], 0xFFFE) + 1):
                if offsets[s]:
                    place = ranges_at + 2 * s + offsets[s] + 2 * (c - starts[s])
                    glyph, = struct.unpack('>H', table[place:place + 2])
                    glyph = (glyph + deltas[s]) & 0xFFFF if glyph else 0
                else:
                    glyph = (c + deltas[s]) & 0xFFFF
                if glyph:
                    have.add(c)
    return have


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    have = set()
    for path in sys.argv[1:]:
        have |= characters(path)
    # Not the private-use characters: the console keeps its own button pictures there.
    have = sorted(c for c in have if c >= 0x20 and not 0xE000 <= c <= 0xF8FF)
    ranges = []
    for c in have:
        if ranges and c == ranges[-1][1] + 1:
            ranges[-1][1] = c
        else:
            ranges.append([c, c])
    print('# The characters a console font draws: one range or character a line, in hex.')
    print('# Made by tools/fontmap.py from the console\'s font files; docs/TRANSLATING.md says which.')
    for a, b in ranges:
        print('%04X' % a if a == b else '%04X-%04X' % (a, b))


if __name__ == '__main__':
    main()
